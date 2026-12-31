package main

import (
	"cmp"
	"crypto/rand"
	"encoding/binary"
	"encoding/json"
	"maps"
	"slices"
	"strconv"
	"strings"
	"sync"
	"time"
)

const (
	lobbyIDBase   = uint64(1)<<56 | uint64(8)<<52 | uint64(0x40000)<<32 // public universe, chat, lobby
	maxLobbies    = 4
	maxMembers    = 32
	maxDataKeys   = 512
	maxDataBytes  = 128 << 10
	reconnectTime = 20 * time.Second

	lobbyPublic = 2

	memberEntered      = 1
	memberLeft         = 2
	memberDisconnected = 4

	enterOK       = 1
	enterNotFound = 2
	enterFull     = 4
)

type lobby struct {
	id         uint64
	owner      uint64
	kind       int
	max        int
	closed     bool
	members    []*client
	data       map[string]string
	memberData map[uint64]map[string]string
}

type client struct {
	person
	key     string
	tab     string
	conn    *conn // nil while the player is reconnecting
	lobbies map[uint64]*lobby
}

type hub struct {
	mu         sync.Mutex
	ice        []string
	clients    map[uint64]*client
	lobbies    map[uint64]*lobby
	graceTimer time.Duration
}

func iceServers(list string) []string {
	if list == "off" {
		return nil
	}
	return strings.FieldsFunc(list, func(c rune) bool { return c == ',' || c == ' ' })
}

func newHub(ice []string) *hub {
	return &hub{ice: ice, clients: map[uint64]*client{}, lobbies: map[uint64]*lobby{}, graceTimer: reconnectTime}
}

type msg map[string]any

func idText(id uint64) string { return strconv.FormatUint(id, 10) }

func (c *client) send(m msg) {
	if c.conn == nil {
		return
	}
	data, _ := json.Marshal(m)
	c.conn.queue(frame{data: data}, true)
}

func (l *lobby) snapshot() msg {
	members := []msg{}
	for _, m := range l.members {
		members = append(members, msg{"id": idText(m.ID), "name": m.Name, "data": l.memberData[m.ID]})
	}
	return msg{"t": "lobby", "lobby": idText(l.id), "owner": idText(l.owner), "type": l.kind, "max": l.max, "members": members, "data": l.data}
}

func (l *lobby) broadcast(m msg) {
	for _, member := range l.members {
		member.send(m)
	}
}

func (l *lobby) joinable() bool { return !l.closed && len(l.members) < l.max }

func (h *hub) connect(p person, key, tab string, cn *conn) *client {
	h.mu.Lock()
	defer h.mu.Unlock()
	c := h.clients[p.ID]
	if c != nil && c.key != key {
		return nil
	}
	if c != nil && c.tab != tab {
		c.send(msg{"t": "elsewhere"})
		h.drop(c, memberLeft)
		c = nil
	}
	if c == nil {
		c = &client{person: p, key: key, tab: tab, lobbies: map[uint64]*lobby{}}
		h.clients[p.ID] = c
	}
	if c.conn != nil {
		c.conn.close()
	}
	c.Name, c.conn = p.Name, cn

	resumed := []string{}
	for id := range c.lobbies {
		resumed = append(resumed, idText(id))
	}
	c.send(msg{"t": "welcome", "id": idText(p.ID), "name": p.Name, "ice": h.ice, "lobbies": resumed})
	for _, l := range c.lobbies {
		l.broadcast(l.snapshot())
	}
	return c
}

func (h *hub) disconnect(c *client, cn *conn) {
	h.mu.Lock()
	defer h.mu.Unlock()
	if c.conn != cn {
		return
	}
	c.conn = nil
	if len(c.lobbies) == 0 {
		h.drop(c, memberLeft)
		return
	}
	time.AfterFunc(h.graceTimer, func() {
		h.mu.Lock()
		defer h.mu.Unlock()
		if c.conn == nil {
			h.drop(c, memberDisconnected)
		}
	})
}

func (h *hub) drop(c *client, change int) {
	for _, l := range slices.Collect(maps.Values(c.lobbies)) {
		h.leave(c, l, change)
	}
	if h.clients[c.ID] == c {
		delete(h.clients, c.ID)
	}
	if c.conn != nil {
		c.conn.close()
		c.conn = nil
	}
}

func (h *hub) leave(c *client, l *lobby, change int) {
	delete(c.lobbies, l.id)
	delete(l.memberData, c.ID)
	l.members = slices.DeleteFunc(l.members, func(m *client) bool { return m == c })
	if len(l.members) == 0 {
		delete(h.lobbies, l.id)
		return
	}
	if l.owner == c.ID {
		l.owner = l.members[0].ID
	}
	l.broadcast(l.snapshot())
	l.broadcast(msg{"t": "member", "lobby": idText(l.id), "id": idText(c.ID), "change": change})
}

func (h *hub) enter(c *client, l *lobby) {
	l.members = append(l.members, c)
	c.lobbies[l.id] = l
	l.broadcast(l.snapshot())
	c.send(msg{"t": "entered", "lobby": idText(l.id), "code": enterOK})
	for _, m := range l.members {
		if m != c {
			m.send(msg{"t": "member", "lobby": idText(l.id), "id": idText(c.ID), "change": memberEntered})
		}
	}
}

type filter struct {
	Key   string `json:"key"`
	Value string `json:"value"`
	Num   bool   `json:"num"`
	Cmp   int    `json:"cmp"`
}

func (f filter) matches(data map[string]string) bool {
	have, ok := data[f.Key]
	order := 0
	if f.Num {
		a, err := strconv.Atoi(have)
		b, _ := strconv.Atoi(f.Value)
		if err != nil {
			return false
		}
		order = cmp.Compare(a, b)
	} else {
		order = strings.Compare(have, f.Value)
	}
	switch f.Cmp {
	case -2:
		return ok && order <= 0
	case -1:
		return ok && order < 0
	case 1:
		return ok && order > 0
	case 2:
		return ok && order >= 0
	case 3:
		return order != 0
	}
	return order == 0
}

type request struct {
	T       string            `json:"t"`
	Call    int               `json:"call"`
	Lobby   uint64            `json:"lobby,string"`
	To      uint64            `json:"to,string"`
	Type    int               `json:"type"`
	Max     int               `json:"max"`
	On      bool              `json:"on"`
	Set     map[string]string `json:"set"`
	Body    string            `json:"body"`
	Data    json.RawMessage   `json:"data"`
	Name    string            `json:"name"`
	Filters []filter          `json:"filters"`
	Slots   int               `json:"slots"`
}

func merge(data, changes map[string]string) {
	size := 0
	for k, v := range data {
		size += len(k) + len(v)
	}
	for k, v := range changes {
		if v == "" {
			delete(data, k)
			continue
		}
		size += len(k) + len(v)
		if len(k) > 255 || size > maxDataBytes || len(data) >= maxDataKeys {
			continue
		}
		data[k] = v
	}
}

func shareLobby(a, b *client) bool {
	for id := range a.lobbies {
		if b.lobbies[id] != nil {
			return true
		}
	}
	return false
}

func newLobbyID() uint64 {
	var n [4]byte
	rand.Read(n[:])
	return lobbyIDBase | uint64(binary.LittleEndian.Uint32(n[:])>>2)
}

func (h *hub) handle(c *client, r request) {
	h.mu.Lock()
	defer h.mu.Unlock()
	if h.clients[c.ID] != c {
		return
	}
	if r.T == "create" {
		if len(c.lobbies) >= maxLobbies {
			c.send(msg{"t": "created", "call": r.Call})
			return
		}
		id := newLobbyID()
		for h.lobbies[id] != nil {
			id = newLobbyID()
		}
		l := &lobby{id: id, owner: c.ID, kind: r.Type, max: min(max(r.Max, 1), maxMembers),
			data: map[string]string{}, memberData: map[uint64]map[string]string{}}
		h.lobbies[l.id] = l
		c.send(msg{"t": "created", "call": r.Call, "lobby": idText(l.id)})
		h.enter(c, l)
		return
	}

	if r.T == "list" {
		found := []msg{}
		for _, l := range h.lobbies {
			if l.kind >= lobbyPublic && l.joinable() && l.max-len(l.members) >= r.Slots && len(found) < 50 &&
				!slices.ContainsFunc(r.Filters, func(f filter) bool { return !f.matches(l.data) }) {
				found = append(found, l.snapshot())
			}
		}
		c.send(msg{"t": "listed", "call": r.Call, "lobbies": found})
		return
	}

	if r.T == "signal" {
		if to := h.clients[r.To]; to != nil && shareLobby(c, to) {
			to.send(msg{"t": "signal", "from": idText(c.ID), "data": r.Data})
		}
		return
	}

	if r.T == "name" {
		c.Name = playerName(r.Name, c.ID)
		c.send(msg{"t": "name", "name": c.Name})
		for _, l := range c.lobbies {
			l.broadcast(l.snapshot())
		}
		return
	}

	l := h.lobbies[r.Lobby]
	if l == nil {
		if r.T == "join" {
			c.send(msg{"t": "entered", "lobby": idText(r.Lobby), "code": enterNotFound})
		} else if r.T == "get" {
			c.send(msg{"t": "nolobby", "lobby": idText(r.Lobby)})
		}
		return
	}
	member := c.lobbies[l.id] != nil
	switch r.T {
	case "join":
		switch {
		case member:
			c.send(l.snapshot())
			c.send(msg{"t": "entered", "lobby": idText(l.id), "code": enterOK})
		case !l.joinable() || len(c.lobbies) >= maxLobbies:
			c.send(msg{"t": "entered", "lobby": idText(l.id), "code": enterFull})
		default:
			h.enter(c, l)
		}
		return
	case "get":
		c.send(l.snapshot())
		return
	}
	if !member {
		return
	}

	switch r.T {
	case "leave":
		h.leave(c, l, memberLeft)
	case "chat":
		l.broadcast(msg{"t": "chat", "lobby": idText(l.id), "from": idText(c.ID), "body": r.Body})
	case "memberdata":
		if l.memberData[c.ID] == nil {
			l.memberData[c.ID] = map[string]string{}
		}
		merge(l.memberData[c.ID], r.Set)
		l.broadcast(l.snapshot())
	}
	if l.owner != c.ID {
		return
	}
	switch r.T {
	case "data":
		merge(l.data, r.Set)
	case "limit":
		l.max = min(max(r.Max, len(l.members)), maxMembers)
	case "type":
		l.kind = r.Type
	case "joinable":
		l.closed = !r.On
	case "owner":
		if !slices.ContainsFunc(l.members, func(m *client) bool { return m.ID == r.To }) {
			return
		}
		l.owner = r.To
	default:
		return
	}
	l.broadcast(l.snapshot())
}

const packetHeader = 10

func (h *hub) relay(c *client, packet []byte) {
	if len(packet) <= packetHeader {
		return
	}
	h.mu.Lock()
	defer h.mu.Unlock()
	to := h.clients[binary.LittleEndian.Uint64(packet)]
	if to == nil || to.conn == nil || !shareLobby(c, to) {
		return
	}
	binary.LittleEndian.PutUint64(packet, c.ID)
	to.conn.queue(frame{data: packet, binary: true}, packet[9] != 0)
}
