package main

import (
	"encoding/json"
	"errors"
	"fmt"
	"html"
	"io"
	"net/http"
	"net/url"
	"regexp"
	"strconv"
	"strings"
	"sync"
	"time"
)

const (
	appID          = "620"
	steamAPI       = "https://api.steampowered.com/"
	steamCommunity = "https://steamcommunity.com/"
)

type steam struct {
	api   string
	web   *http.Client
	files *http.Client
	pages *cache
}

func newSteam() *steam {
	return &steam{
		api: steamAPI,
		web: &http.Client{Timeout: 20 * time.Second},
		files: &http.Client{CheckRedirect: func(r *http.Request, _ []*http.Request) error {
			if !isSteamFile(r.URL.String()) {
				return errors.New("redirected away from steam")
			}
			return nil
		}},
		pages: &cache{items: map[string]cached{}},
	}
}

// steam answers bursts of page requests with 429
const (
	cachePages = 200
	cacheLife  = 10 * time.Minute
)

type cached struct {
	page string
	at   time.Time
}

type cache struct {
	mu    sync.Mutex
	items map[string]cached
}

func (c *cache) get(address string) (string, bool) {
	c.mu.Lock()
	defer c.mu.Unlock()
	item, ok := c.items[address]
	return item.page, ok && time.Since(item.at) < cacheLife
}

func (c *cache) put(address, page string) {
	c.mu.Lock()
	defer c.mu.Unlock()
	if len(c.items) >= cachePages {
		for old := range c.items {
			delete(c.items, old)
			break
		}
	}
	c.items[address] = cached{page, time.Now()}
}

func (s *steam) read(req *http.Request) ([]byte, error) {
	res, err := s.web.Do(req)
	if err != nil {
		return nil, err
	}
	defer res.Body.Close()
	if res.StatusCode != http.StatusOK {
		return nil, fmt.Errorf("steam answered %d", res.StatusCode)
	}
	return io.ReadAll(io.LimitReader(res.Body, 16<<20))
}

func (s *steam) page(address string) (string, error) {
	if page, ok := s.pages.get(address); ok {
		return page, nil
	}
	req, err := http.NewRequest("GET", address, nil)
	if err != nil {
		return "", err
	}
	body, err := s.read(req)
	if err != nil {
		return "", err
	}
	s.pages.put(address, string(body))
	return string(body), nil
}

var (
	xmlName   = regexp.MustCompile(`(?s)<steamID><!\[CDATA\[(.*?)\]\]>`)
	xmlAvatar = regexp.MustCompile(`(?s)<avatarFull><!\[CDATA\[(.*?)\]\]>`)
)

func first(re *regexp.Regexp, text string) string {
	if m := re.FindStringSubmatch(text); m != nil {
		return html.UnescapeString(m[1])
	}
	return ""
}

func (s *steam) profile(id string) (any, error) {
	page, err := s.page(steamCommunity + "profiles/" + id + "/?xml=1")
	if err != nil {
		return nil, err
	}
	return map[string]string{"name": first(xmlName, page), "avatar": first(xmlAvatar, page)}, nil
}

type details map[string]any

func (d details) text(key string) string { return fmt.Sprint(d[key]) }

func (s *steam) details(ids []string) ([]details, error) {
	form := url.Values{"itemcount": {strconv.Itoa(len(ids))}}
	for i, id := range ids {
		form.Set(fmt.Sprintf("publishedfileids[%d]", i), id)
	}
	req, _ := http.NewRequest("POST", s.api+"ISteamRemoteStorage/GetPublishedFileDetails/v1/", strings.NewReader(form.Encode()))
	req.Header.Set("Content-Type", "application/x-www-form-urlencoded")
	body, err := s.read(req)
	if err != nil {
		return nil, err
	}
	var reply struct {
		Response struct {
			Items []details `json:"publishedfiledetails"`
		} `json:"response"`
	}
	if err := json.Unmarshal(body, &reply); err != nil {
		return nil, err
	}
	items := []details{}
	for _, item := range reply.Response.Items {
		if item.text("result") != "1" || item.text("consumer_app_id") == appID {
			items = append(items, item)
		}
	}
	return items, nil
}

var (
	listedItem = regexp.MustCompile(`filedetails/\?id=(\d+)`)
	totalItems = regexp.MustCompile(`total_count\\*":(\d+)`)
	stars      = regexp.MustCompile(`(\d)-star_large`)
	ratings    = regexp.MustCompile(`([\d,]+) ratings`)
)

func (s *steam) browse(q url.Values) (any, error) {
	params := url.Values{"appid": {appID}, "section": {"readytouseitems"}, "p": {"1"}}
	set := func(to, from string) {
		if v := q.Get(from); v != "" {
			params.Set(to, v)
		}
	}
	set("p", "page")
	set("days", "days")
	set("requiredtags[]", "tag")
	if q.Get("search") != "" {
		params.Set("browsesort", "textsearch")
		set("searchtext", "search")
	} else {
		params.Set("browsesort", "trend")
		set("browsesort", "sort")
	}
	page, err := s.page(steamCommunity + "workshop/browse/?" + params.Encode())
	if err != nil {
		return nil, err
	}
	var ids []string
	seen := map[string]bool{}
	for _, m := range listedItem.FindAllStringSubmatch(page, -1) {
		if !seen[m[1]] {
			seen[m[1]] = true
			ids = append(ids, m[1])
		}
	}
	total, err := strconv.Atoi(first(totalItems, page))
	if err != nil {
		total = len(ids)
	}
	maps := []details{}
	if len(ids) > 0 {
		items, err := s.details(ids)
		if err != nil {
			return nil, err
		}
		for _, item := range items {
			// collections are listed too, their file is a picture
			if strings.HasSuffix(item.text("filename"), ".bsp") {
				maps = append(maps, item)
			}
		}
	}
	return map[string]any{"total": total, "items": maps}, nil
}

func (s *steam) votes(id string) (any, error) {
	page, err := s.page(steamCommunity + "sharedfiles/filedetails/?id=" + id)
	if err != nil {
		return nil, err
	}
	score, _ := strconv.Atoi(first(stars, page))
	count, _ := strconv.Atoi(strings.ReplaceAll(first(ratings, page), ",", ""))
	return map[string]any{"score": float64(score) / 5, "ratings": count}, nil
}

func (s *steam) handle(w http.ResponseWriter, r *http.Request) {
	q := r.URL.Query()
	var ids []string
	for id := range strings.SplitSeq(q.Get("id"), ",") {
		if _, err := strconv.ParseUint(id, 10, 64); err == nil && len(ids) < 50 {
			ids = append(ids, id)
		}
	}
	var result any
	var err error
	switch what := r.PathValue("what"); {
	case what == "file" && isSteamFile(q.Get("url")):
		s.file(w, r, q.Get("url"))
		return
	case what == "browse":
		result, err = s.browse(q)
	case what == "details" && len(ids) > 0:
		result, err = s.details(ids)
	case what == "votes" && len(ids) > 0:
		result, err = s.votes(ids[0])
	case what == "profile" && len(ids) > 0:
		result, err = s.profile(ids[0])
	default:
		w.WriteHeader(http.StatusNotFound)
		return
	}
	if err != nil {
		sendJSON(w, http.StatusBadGateway, map[string]string{"error": err.Error()})
		return
	}
	sendJSON(w, 200, result)
}

func (s *steam) file(w http.ResponseWriter, r *http.Request, address string) {
	req, _ := http.NewRequestWithContext(r.Context(), "GET", address, nil)
	res, err := s.files.Do(req)
	if err != nil {
		w.WriteHeader(http.StatusBadGateway)
		return
	}
	defer res.Body.Close()
	kind := res.Header.Get("Content-Type")
	// these are other people's uploads, they must never run as a page of ours
	if !strings.HasPrefix(kind, "image/") || strings.Contains(kind, "svg") {
		kind = "application/octet-stream"
	}
	w.Header().Set("Content-Type", kind)
	w.Header().Set("Cache-Control", "no-store")
	if res.ContentLength >= 0 {
		w.Header().Set("Content-Length", strconv.FormatInt(res.ContentLength, 10))
	}
	w.WriteHeader(res.StatusCode)
	io.Copy(w, res.Body)
}
