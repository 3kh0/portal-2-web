package main

import (
	"context"
	"encoding/binary"
	"encoding/json"
	"fmt"
	"io"
	"net/http"
	"net/http/httptest"
	"os"
	"path/filepath"
	"testing"
	"time"

	"github.com/coder/websocket"
)

type world struct {
	t *testing.T
	s *server
	*httptest.Server
}

func start(t *testing.T) *world {
	game := t.TempDir()
	os.MkdirAll(filepath.Join(game, "portal2", "maps"), 0o755)
	os.WriteFile(filepath.Join(game, "portal2", "pak01_dir.vpk"), []byte("0123456789"), 0o644)
	os.WriteFile(filepath.Join(game, "portal2", "big.bik"), append(make([]byte, pieceSize), "end"...), 0o644)
	os.WriteFile(filepath.Join(game, "portal2", "maps", "SP_Test.bsp"), []byte("map"), 0o644)

	s := &server{assets: newAssets(t.TempDir(), game), hub: newHub(nil)}
	s.hub.graceTimer = 200 * time.Millisecond
	mux := http.NewServeMux()
	mux.HandleFunc("GET /net", s.handleNet)
	mux.HandleFunc("GET /game/files.json", s.assets.handleFiles)
	mux.HandleFunc("GET /game/{piece...}", s.assets.handlePiece)
	mux.HandleFunc("GET /", s.assets.handle)
	w := &world{t, s, httptest.NewServer(isolate(mux))}
	t.Cleanup(w.Close)
	return w
}

type player struct {
	t  *testing.T
	ws *websocket.Conn
	id string
}

func key(n int) string { return fmt.Sprintf("%032d", n) }

func (w *world) join(n int, tab string) *player {
	w.t.Helper()
	ws, _, err := websocket.Dial(context.Background(), w.URL+"/net", nil)
	if err != nil {
		w.t.Fatal(err)
	}
	p := &player{w.t, ws, idText(playerID(key(n)))}
	w.t.Cleanup(func() { ws.CloseNow() })
	p.send(msg{"key": key(n), "tab": tab})
	return p
}

func (p *player) send(m msg) {
	data, _ := json.Marshal(m)
	p.ws.Write(context.Background(), websocket.MessageText, data)
}

func (p *player) read() (websocket.MessageType, []byte, error) {
	ctx, cancel := context.WithTimeout(context.Background(), 2*time.Second)
	defer cancel()
	return p.ws.Read(ctx)
}

func (p *player) wait(kind string) msg {
	p.t.Helper()
	for {
		_, data, err := p.read()
		if err != nil {
			p.t.Fatalf("waiting for %q: %v", kind, err)
		}
		var m msg
		json.Unmarshal(data, &m)
		if m["t"] == kind {
			return m
		}
	}
}

func (p *player) create(kind int) string {
	p.t.Helper()
	p.send(msg{"t": "create", "call": 1, "type": kind, "max": 2})
	lobby := p.wait("created")["lobby"].(string)
	p.wait("entered")
	return lobby
}

func (p *player) enter(lobby string) float64 {
	p.t.Helper()
	p.send(msg{"t": "join", "lobby": lobby})
	return p.wait("entered")["code"].(float64)
}

func packet(to uint64, text string) []byte {
	return append(binary.LittleEndian.AppendUint64(nil, to), append([]byte{3, 0}, text...)...)
}

func TestLobbyAndRelay(t *testing.T) {
	w := start(t)
	a, b, c := w.join(1, "a"), w.join(2, "b"), w.join(3, "c")
	lobby := a.create(1)
	a.send(msg{"t": "data", "lobby": lobby, "set": msg{"system:network": "LIVE"}})
	a.wait("lobby")
	if code := b.enter(lobby); code != enterOK {
		t.Fatalf("join answered %v", code)
	}
	if m := a.wait("member"); m["id"] != b.id || m["change"] != float64(memberEntered) {
		t.Fatalf("host saw %v", m)
	}
	if code := c.enter(lobby); code != enterFull {
		t.Fatalf("a full lobby answered %v", code)
	}
	b.send(msg{"t": "data", "lobby": lobby, "set": msg{"system:network": "hacked"}})
	b.send(msg{"t": "get", "lobby": lobby})
	if m := b.wait("lobby"); m["data"].(map[string]any)["system:network"] != "LIVE" {
		t.Fatalf("only the owner may change a lobby: %v", m)
	}

	c.ws.Write(context.Background(), websocket.MessageBinary, packet(playerID(key(1)), "outsider"))
	b.ws.Write(context.Background(), websocket.MessageBinary, packet(playerID(key(1)), "hello"))
	for {
		kind, data, err := a.read()
		if err != nil {
			t.Fatal(err)
		}
		if kind != websocket.MessageBinary {
			continue
		}
		if from := binary.LittleEndian.Uint64(data); from != playerID(key(2)) || data[8] != 3 || string(data[packetHeader:]) != "hello" {
			t.Fatalf("got %q from %d", data[packetHeader:], from)
		}
		break
	}

	a.send(msg{"t": "leave", "lobby": lobby})
	for b.wait("lobby")["owner"] != b.id {
	}
	if m := b.wait("member"); m["change"] != float64(memberLeft) {
		t.Fatalf("saw %v", m)
	}
}

func TestReconnect(t *testing.T) {
	w := start(t)
	a, b := w.join(1, "a"), w.join(2, "b")
	lobby := a.create(0)
	b.enter(lobby)
	b.ws.CloseNow()
	time.Sleep(50 * time.Millisecond)
	b = w.join(2, "b")
	if m := b.wait("welcome"); fmt.Sprint(m["lobbies"]) != "["+lobby+"]" {
		t.Fatalf("same tab lost its lobby: %v", m)
	}
	w.join(2, "b2")
	b.wait("elsewhere")
	for a.wait("member")["change"] != float64(memberLeft) {
	}
	b = w.join(2, "b2")
	b.enter(lobby)
	b.ws.CloseNow()
	for a.wait("member")["change"] != float64(memberDisconnected) {
	}
}

func TestLobbySearch(t *testing.T) {
	w := start(t)
	a, b := w.join(1, "a"), w.join(2, "b")
	lobby := a.create(lobbyPublic)
	a.send(msg{"t": "data", "lobby": lobby, "set": msg{"game:mode": "coop", "skill": "5"}})
	a.wait("lobby")
	for _, test := range []struct {
		filter msg
		found  int
	}{
		{msg{"key": "game:mode", "value": "coop"}, 1},
		{msg{"key": "game:mode", "value": "sp"}, 0},
		{msg{"key": "skill", "value": "10", "num": true, "cmp": -1}, 1},
		{msg{"key": "skill", "value": "5", "num": true, "cmp": 1}, 0},
	} {
		b.send(msg{"t": "list", "filters": []msg{test.filter}})
		if got := len(b.wait("listed")["lobbies"].([]any)); got != test.found {
			t.Errorf("%v found %d", test.filter, got)
		}
	}
}

func TestSomebodyElsesNumber(t *testing.T) {
	w := start(t)
	a := w.join(1, "a")
	a.wait("welcome")
	if c := w.s.hub.connect(person{ID: playerID(key(1))}, key(2), "a", newConn()); c != nil {
		t.Fatal("a player was replaced without their key")
	}
	if id := playerID("0123456789abcdef0123456789abcdef"); idText(id) != "76561202049560894" {
		t.Fatalf("id is %d", id)
	}
}

func TestAssets(t *testing.T) {
	w := start(t)
	get := func(path, byteRange string) (int, string) {
		req, _ := http.NewRequest("GET", w.URL+path, nil)
		if byteRange != "" {
			req.Header.Set("Range", byteRange)
		}
		res, err := http.DefaultTransport.RoundTrip(req)
		if err != nil {
			t.Fatal(err)
		}
		defer res.Body.Close()
		body, _ := io.ReadAll(res.Body)
		return res.StatusCode, string(body)
	}
	for _, test := range []struct {
		path, byteRange string
		code            int
		body            string
	}{
		{"/game/Portal2/PAK01_dir.vpk/0", "", 200, "0123456789"},
		{"/game/portal2/pak01_dir.vpk/1", "", 404, ""},
		{"/game/portal2/pak01_dir.vpk/-1", "", 404, ""},
		{"/game/portal2/pak01_dir.vpk", "", 404, ""},
		{"/game/portal2/big.bik/1", "", 200, "end"},
		{"/game/portal2/missing.txt/0", "", 404, ""},
		{"/game/..%2f..%2fetc/passwd/0", "", 404, ""},
		{"/game/files.json", "", 200, `{"portal2/big.bik":1048579,"portal2/maps/sp_test.bsp":3,"portal2/pak01_dir.vpk":10}` + "\n"},
		{"/server/main.go", "", 404, ""},
		{"/.git/config", "", 404, ""},
	} {
		if code, body := get(test.path, test.byteRange); code != test.code || body != test.body {
			t.Errorf("%s answered %d %q", test.path, code, body)
		}
	}
}
