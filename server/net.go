package main

import (
	"context"
	"encoding/json"
	"net/http"
	"sync"
	"time"

	"github.com/coder/websocket"
)

const (
	queueLength   = 512
	queueForGame  = 128 // late game packets are worthless, so only a few may wait
	maxMessage    = 256 << 10
	messageRate   = 400
	messageBurst  = 1200
	pingEvery     = 15 * time.Second
	helloDeadline = 10 * time.Second
	statusTaken   = websocket.StatusCode(4001)
)

type frame struct {
	data   []byte
	binary bool
}

type conn struct {
	out  chan frame
	gone chan struct{}
	once sync.Once
}

func newConn() *conn { return &conn{out: make(chan frame, queueLength), gone: make(chan struct{})} }

func (c *conn) close() { c.once.Do(func() { close(c.gone) }) }

func (c *conn) queue(f frame, important bool) {
	if !important && len(c.out) > queueForGame {
		return
	}
	select {
	case c.out <- f:
	default:
		if important {
			c.close()
		}
	}
}

func (s *server) handleNet(w http.ResponseWriter, r *http.Request) {
	ws, err := websocket.Accept(w, r, nil)
	if err != nil {
		return
	}
	defer ws.CloseNow()
	ws.SetReadLimit(maxMessage)
	ctx, cancel := context.WithCancel(r.Context())
	defer cancel()

	var hello struct{ Key, Name, Tab string }
	helloCtx, done := context.WithTimeout(ctx, helloDeadline)
	_, data, err := ws.Read(helloCtx)
	done()
	if err != nil || json.Unmarshal(data, &hello) != nil || len(hello.Key) < 32 {
		return
	}
	id := playerID(hello.Key)

	cn := newConn()
	player := s.hub.connect(person{ID: id, Name: playerName(hello.Name, id)}, hello.Key, hello.Tab, cn)
	if player == nil {
		ws.Close(statusTaken, "somebody else has this number")
		return
	}
	defer s.hub.disconnect(player, cn)
	go func() {
		defer cancel()
		write(ctx, ws, cn)
	}()

	tokens, last := float64(messageBurst), time.Now()
	for {
		kind, data, err := ws.Read(ctx)
		if err != nil {
			return
		}
		now := time.Now()
		tokens = min(messageBurst, tokens+now.Sub(last).Seconds()*messageRate) - 1
		last = now
		if tokens < 0 {
			ws.Close(websocket.StatusPolicyViolation, "too many messages")
			return
		}
		if kind == websocket.MessageBinary {
			s.hub.relay(player, data)
			continue
		}
		var req request
		if json.Unmarshal(data, &req) == nil {
			s.hub.handle(player, req)
		}
	}
}

func write(ctx context.Context, ws *websocket.Conn, cn *conn) {
	send := func(f frame) bool {
		kind := websocket.MessageText
		if f.binary {
			kind = websocket.MessageBinary
		}
		ctx, cancel := context.WithTimeout(ctx, 10*time.Second)
		defer cancel()
		return ws.Write(ctx, kind, f.data) == nil
	}
	ping := time.NewTicker(pingEvery)
	defer ping.Stop()
	for {
		select {
		case <-ctx.Done():
			return
		case f := <-cn.out:
			if !send(f) {
				return
			}
		case <-ping.C:
			pingCtx, cancel := context.WithTimeout(ctx, 10*time.Second)
			err := ws.Ping(pingCtx)
			cancel()
			if err != nil {
				return
			}
		case <-cn.gone:
			for len(cn.out) > 0 && send(<-cn.out) {
			}
			return
		}
	}
}
