package main

import (
	"cmp"
	"context"
	"encoding/json"
	"errors"
	"log"
	"net/http"
	"os"
	"os/signal"
	"syscall"
	"time"
)

type server struct {
	assets *assets
	steam  *steam
	hub    *hub
}

func env(name, fallback string) string { return cmp.Or(os.Getenv(name), fallback) }

func main() {
	s := &server{assets: newAssets(env("WEB_DIR", "."), env("ASSETS_DIR", "Portal 2")), steam: newSteam()}
	assetsURL := env("ASSETS_URL", "/game/")
	if assetsURL == "/game/" && !s.assets.hasGame() {
		log.Fatal("no game files, set ASSETS_URL to the bucket or ASSETS_DIR to a Portal 2 folder")
	}
	s.hub = newHub(iceServers(env("STUN_URLS", "stun:stun.cloudflare.com:3478")))

	mux := http.NewServeMux()
	mux.HandleFunc("GET /healthz", func(w http.ResponseWriter, r *http.Request) { w.Write([]byte("ok\n")) })
	mux.HandleFunc("GET /net", s.handleNet)
	mux.HandleFunc("GET /steam/{what}", s.steam.handle)
	mux.HandleFunc("GET /config.json", func(w http.ResponseWriter, r *http.Request) { sendJSON(w, 200, map[string]string{"assets": assetsURL}) })
	mux.HandleFunc("GET /game/files.json", s.assets.handleFiles)
	mux.HandleFunc("GET /game/{piece...}", s.assets.handlePiece)
	mux.HandleFunc("GET /", s.assets.handle)

	srv := &http.Server{Addr: env("LISTEN", "127.0.0.1:"+env("PORT", "8080")), Handler: isolate(mux), ReadHeaderTimeout: 10 * time.Second}
	stop, cancel := signal.NotifyContext(context.Background(), os.Interrupt, syscall.SIGTERM)
	defer cancel()
	go func() {
		<-stop.Done()
		ctx, cancel := context.WithTimeout(context.Background(), 5*time.Second)
		defer cancel()
		srv.Shutdown(ctx)
	}()
	log.Printf("Portal 2 is on http://%s/", srv.Addr)
	if err := srv.ListenAndServe(); !errors.Is(err, http.ErrServerClosed) {
		log.Fatal(err)
	}
}

// the game needs shared memory, browsers only allow it on isolated pages
func isolate(next http.Handler) http.Handler {
	return http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) {
		h := w.Header()
		h.Set("Cross-Origin-Opener-Policy", "same-origin")
		h.Set("Cross-Origin-Embedder-Policy", "require-corp")
		h.Set("X-Content-Type-Options", "nosniff")
		h.Set("Referrer-Policy", "same-origin")
		next.ServeHTTP(w, r)
	})
}

func sendJSON(w http.ResponseWriter, code int, data any) {
	w.Header().Set("Content-Type", "application/json")
	w.Header().Set("Cache-Control", "no-store")
	w.WriteHeader(code)
	json.NewEncoder(w).Encode(data)
}
