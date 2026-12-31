package main

import (
	"io"
	"io/fs"
	"net/http"
	"net/url"
	"os"
	"path"
	"path/filepath"
	"slices"
	"strconv"
	"strings"
)

var webFiles = []string{
	"wasm/index.html", "wasm/steam_local.js", "wasm/net.js", "wasm/map_tool.js", "wasm/next_maps.json", "wasm/favicon.ico", "wasm/icon.png",
	"build-wasm/portal2_wasm_client.js", "build-wasm/portal2_wasm_client.wasm",
	"build-wasm/p2vbsp.js", "build-wasm/p2vbsp.wasm", "build-wasm/p2vvis.js", "build-wasm/p2vvis.wasm", "build-wasm/p2vrad.js", "build-wasm/p2vrad.wasm",
}

const pieceSize = 1 << 20

type assets struct {
	web   string
	files map[string]string // the game asks in any case, disks on linux care
	sizes map[string]int64
}

func newAssets(web, game string) *assets {
	a := &assets{web: web, files: map[string]string{}, sizes: map[string]int64{}}
	filepath.WalkDir(game, func(name string, entry fs.DirEntry, err error) error {
		if err != nil {
			return err
		}
		if entry.IsDir() {
			return nil
		}
		info, err := entry.Info()
		if err != nil {
			return err
		}
		rel, _ := filepath.Rel(game, name)
		key := strings.ToLower(filepath.ToSlash(rel))
		a.files[key], a.sizes[key] = name, info.Size()
		return nil
	})
	return a
}

func (a *assets) hasGame() bool { return a.files["portal2/pak01_dir.vpk"] != "" }

func (a *assets) handleFiles(w http.ResponseWriter, r *http.Request) { sendJSON(w, 200, a.sizes) }

func (a *assets) handlePiece(w http.ResponseWriter, r *http.Request) {
	name, number := path.Split(r.PathValue("piece"))
	name = strings.ToLower(strings.TrimSuffix(name, "/"))
	n, err := strconv.ParseInt(number, 10, 32)
	if err != nil || n < 0 || a.files[name] == "" || n*pieceSize >= a.sizes[name] {
		w.WriteHeader(http.StatusNotFound)
		return
	}
	f, err := os.Open(a.files[name])
	if err != nil {
		w.WriteHeader(http.StatusNotFound)
		return
	}
	defer f.Close()
	w.Header().Set("Content-Type", "application/octet-stream")
	w.Header().Set("Cache-Control", "private, max-age=31536000, immutable")
	w.Header().Set("Content-Length", strconv.FormatInt(min(pieceSize, a.sizes[name]-n*pieceSize), 10))
	io.Copy(w, io.NewSectionReader(f, n*pieceSize, pieceSize))
}

func (a *assets) handle(w http.ResponseWriter, r *http.Request) {
	name := strings.TrimPrefix(r.URL.Path, "/")
	if name == "" {
		name = webFiles[0]
	}
	if name == "favicon.ico" || name == "icon.png" {
		name = "wasm/" + name
	}
	if !slices.Contains(webFiles, name) {
		w.WriteHeader(http.StatusNotFound)
		return
	}
	// the browser keeps compiled wasm only for files it may cache
	w.Header().Set("Cache-Control", "no-cache")
	file := filepath.Join(a.web, name)
	w.Header().Set("Vary", "Accept-Encoding")
	for _, enc := range []struct{ name, ext string }{{"br", ".br"}, {"gzip", ".gz"}} {
		if !strings.Contains(r.Header.Get("Accept-Encoding"), enc.name) || r.Header.Get("Range") != "" {
			continue
		}
		if _, err := os.Stat(file + enc.ext); err == nil {
			w.Header().Set("Content-Encoding", enc.name)
			w.Header().Set("Content-Type", contentTypes[path.Ext(name)])
			serveFile(w, r, file+enc.ext)
			return
		}
	}
	serveFile(w, r, file)
}

var contentTypes = map[string]string{
	".html": "text/html; charset=utf-8", ".js": "text/javascript; charset=utf-8", ".wasm": "application/wasm",
	".ico": "image/x-icon", ".png": "image/png", ".json": "application/json",
}

func serveFile(w http.ResponseWriter, r *http.Request, name string) {
	f, err := os.Open(name)
	if err != nil {
		w.WriteHeader(http.StatusNotFound)
		return
	}
	defer f.Close()
	info, err := f.Stat()
	if err != nil || info.IsDir() {
		w.WriteHeader(http.StatusNotFound)
		return
	}
	if w.Header().Get("Content-Type") == "" {
		kind := contentTypes[strings.ToLower(filepath.Ext(name))]
		if kind == "" {
			kind = "application/octet-stream"
		}
		w.Header().Set("Content-Type", kind)
	}
	http.ServeContent(w, r, "", info.ModTime(), f)
}

func isSteamFile(raw string) bool {
	u, err := url.Parse(raw)
	return err == nil && u.Scheme == "https" && u.User == nil && u.Port() == "" &&
		(strings.HasSuffix(u.Hostname(), ".steamusercontent.com") || strings.HasSuffix(u.Hostname(), ".steamstatic.com"))
}
