(() => {
  const encoder = new TextEncoder();
  const files = new Map();
  const previews = new Set();
  const load = (key, fallback) => JSON.parse(localStorage.getItem('steam.' + key)) ?? fallback;
  const save = (key, value) => localStorage.setItem('steam.' + key, JSON.stringify(value));
  const FIRST_STEAM_USER = 76561197960265730n;
  const now = () => Math.floor(Date.now() / 1000);
  const fileUrl = (url) => '/steam/file?url=' + encodeURIComponent(url);

  async function api(path, params) {
    const res = await fetch(`/steam/${path}?${new URLSearchParams(params)}`);
    if (!res.ok) throw new Error(`steam ${path} failed: ${res.status}`);
    return res.json();
  }

  function remember(item) {
    if (item.result !== 1) return;
    files.set(item.hcontent_file, item.file_url);
    files.set(item.hcontent_preview, item.preview_url);
    previews.add(item.hcontent_preview);
  }

  async function details(id) {
    let item;
    try {
      [item] = await api('details', { id });
      if (item && load('subscriptions', {})[id]) save('details.' + id, item);
    } catch (e) {
      item = load('details.' + id);
    }
    if (!item) throw new Error('no details for ' + id);
    remember(item);
    return [
      item.result, item.title, item.description, item.hcontent_file, item.hcontent_preview, item.creator,
      item.time_created, item.time_updated, (item.tags || []).map((t) => t.tag).join(','), item.filename,
      item.file_size, item.preview_file_size || 0,
    ].map((v) => String(v ?? '').replaceAll('\x1f', ' ')).join('\x1f');
  }

  async function download(handle, call) {
    const url = files.get(handle);
    if (!url) throw new Error('unknown file ' + handle);
    const cache = await caches.open('steam-workshop');
    const cached = await cache.match(fileUrl(url));
    if (cached) return new Uint8Array(await cached.arrayBuffer());

    const res = await fetch(fileUrl(url));
    if (!res.ok) throw new Error('download failed: ' + res.status);
    const total = Number(res.headers.get('Content-Length')) || 0;
    const chunks = [];
    let got = 0;
    for (const reader = res.body.getReader(); ;) {
      const { done, value } = await reader.read();
      if (done) break;
      chunks.push(value);
      got += value.length;
      if (total) Module.steamProgress(call, got, total);
    }
    if (total && got !== total) throw new Error('download was cut short');
    let blob = new Blob(chunks);
    if (previews.has(handle)) blob = await toJpeg(blob);
    await cache.put(fileUrl(url), new Response(blob)).catch((e) => console.warn('could not keep the download', e));
    return new Uint8Array(await blob.arrayBuffer());
  }

  async function profile(id) {
    const { name, avatar } = p2net.people.get(id) ?? (BigInt(id) < FIRST_STEAM_USER ? {} : await api('profile', { id }));
    const image = avatar && await createImageBitmap(await (await fetch(fileUrl(avatar))).blob());
    const parts = [encoder.encode((name || 'Unknown') + '\0')];
    for (const size of [32, 64, 184]) {
      const ctx = new OffscreenCanvas(size, size).getContext('2d');
      ctx.fillRect(0, 0, size, size);
      if (image) {
        ctx.drawImage(image, 0, 0, size, size);
      } else {
        ctx.fillStyle = '#fff';
        ctx.font = `${size / 2}px monospace`;
        ctx.textAlign = 'center';
        ctx.textBaseline = 'middle';
        ctx.fillText('>_', size / 2, size / 2);
      }
      parts.push(new Uint8Array(ctx.getImageData(0, 0, size, size).data.buffer));
    }
    return new Uint8Array(await new Blob(parts).arrayBuffer());
  }

  // the game only reads jpeg thumbnails, authors also upload png
  async function toJpeg(blob) {
    const image = await createImageBitmap(blob);
    const scale = Math.min(1, 1024 / image.width);
    const canvas = new OffscreenCanvas(Math.round(image.width * scale), Math.round(image.height * scale));
    canvas.getContext('2d').drawImage(image, 0, 0, canvas.width, canvas.height);
    return canvas.convertToBlob({ type: 'image/jpeg', quality: 0.9 });
  }

  const pairs = (record) => Object.entries(record).map(([id, time]) => `${id}:${time}`).join(',');

  function subscribe(id, on, notify) {
    const subs = load('subscriptions', {});
    if (!!subs[id] === on) return;
    if (on) subs[id] = now();
    else {
      delete subs[id];
      localStorage.removeItem('steam.details.' + id);
    }
    save('subscriptions', subs);
    if (notify) Module.steamReply(0, 1, encoder.encode(`${on ? 'subscribed' : 'unsubscribed'}\x1f${id}`));
  }

  // EWorkshopEnumerationType: ranked, recent, trending, favorites, voted, content, first to rate
  const sorts = { 0: 'toprated', 1: 'mostrecent', 2: 'trend' };

  const requests = {
    details,
    download,
    profile,
    subscriptions: () => pairs(load('subscriptions', {})),
    subscribe: (id) => subscribe(id, true, true),
    unsubscribe: (id) => subscribe(id, false, true),
    actions: (action) => pairs(load('actions.' + action, {})),
    action: (arg) => {
      const [action, id] = arg.split(',');
      save('actions.' + action, { ...load('actions.' + action, {}), [id]: now() });
    },
    votes: async (id) => {
      const { score, ratings } = await api('votes', { id });
      return `${score},${ratings}`;
    },
    myvote: (id) => String(load('votes', {})[id] || 0),
    vote: (arg) => {
      const [id, vote] = arg.split(',');
      save('votes', { ...load('votes', {}), [id]: Number(vote) });
    },
    browse: async (arg) => {
      const [type, start, count, days, tag] = arg.split(',');
      const { items } = await api('browse', { sort: sorts[type] || 'trend', page: Math.floor(start / 30) + 1, days, tag });
      return items.slice(start % 30).slice(0, Number(count)).map((i) => i.publishedfileid + ':0').join(',');
    },
    overlay: (arg) => {
      const url = new URL(arg);
      if (url.hostname.endsWith('steamcommunity.com')) openBrowser(url);
      else window.open(url, '_blank', 'noopener');
    },
    stats: () => localStorage.getItem('stats') ?? '',
    savestats: (stats) => localStorage.setItem('stats', stats),
    fullscreen: (on) => Module.setFullscreen(on === '1'),
    ...p2net.requests,
  };

  window.steamRequest = async (call, verb, arg) => {
    try {
      let result = await requests[verb](arg, call);
      if (typeof result === 'string') result = encoder.encode(result);
      if (call) Module.steamReply(call, 1, result);
    } catch (e) {
      console.error(e);
      if (call) Module.steamReply(call, 0);
    }
  };

  const panel = document.getElementById('workshop');
  const list = panel.querySelector('.items');
  const status = panel.querySelector('.status');
  const search = panel.querySelector('input');
  const sort = panel.querySelector('select[name=sort]');
  const tag = panel.querySelector('select[name=tag]');
  let page = 0;
  let query = 0;
  let loading = false;
  let shown = new Set();

  function el(name, props, ...children) {
    const node = Object.assign(document.createElement(name), props);
    node.append(...children);
    return node;
  }

  function tile(item) {
    const id = item.publishedfileid;
    const button = el('button');
    const label = () => { button.textContent = load('subscriptions', {})[id] ? '[-] remove' : '[+] add to queue'; };
    label();
    button.onclick = () => {
      subscribe(id, !load('subscriptions', {})[id], true);
      label();
    };
    return el('li', {},
      el('img', { src: fileUrl(item.preview_url), alt: '', loading: 'lazy' }),
      el('h2', { textContent: item.title }),
      el('p', { textContent: `${(item.file_size / 1e6).toFixed(1)} MB, ${Number(item.subscriptions).toLocaleString()} subscribers` }),
      button);
  }

  function show(items) {
    for (const item of items) {
      if (item.result !== 1 || !item.filename.endsWith('.bsp') || shown.has(item.publishedfileid)) continue;
      shown.add(item.publishedfileid);
      list.append(tile(item));
    }
  }

  async function more() {
    if (loading || page < 0) return;
    loading = true;
    const current = query;
    status.textContent = 'loading...';
    try {
      const text = search.value.trim();
      const id = text.match(/[?&]id=(\d+)/)?.[1] || text.match(/^\d{6,}$/)?.[0];
      const result = id
        ? { items: await api('details', { id }), total: 1 }
        : await api('browse', { page: ++page, sort: sort.value, tag: tag.value, search: text });
      if (current !== query) return;
      show(result.items);
      if (id || !result.items.length) page = -1;
      status.textContent = shown.size ? `${shown.size} of ${result.total.toLocaleString()}` : 'nothing found';
    } catch (e) {
      if (current === query) status.textContent = `could not reach the workshop (${e.message})`;
    } finally {
      if (current === query) loading = false;
    }
  }

  function restart() {
    query++;
    page = 0;
    loading = false;
    shown = new Set();
    list.replaceChildren();
    more();
  }

  function openBrowser(url) {
    search.value = url.searchParams.get('id') ? url.href : '';
    const wanted = url.searchParams.get('requiredtags[]');
    if (wanted) tag.value = wanted;
    panel.classList.remove('hidden');
    search.focus();
    restart();
  }

  function closeBrowser() {
    panel.classList.add('hidden');
    document.activeElement?.blur();
  }

  let typing;
  search.oninput = () => {
    clearTimeout(typing);
    typing = setTimeout(restart, 400);
  };
  sort.onchange = tag.onchange = restart;
  panel.querySelector('.close').onclick = closeBrowser;
  list.onscroll = () => {
    if (list.scrollTop + list.clientHeight > list.scrollHeight - 400) more();
  };

  window.addEventListener('keydown', (e) => {
    if (panel.classList.contains('hidden')) return;
    if (e.key === 'Escape') {
      closeBrowser();
      e.preventDefault();
    }
    e.stopImmediatePropagation();
  }, true);
  for (const type of ['keyup', 'keypress']) {
    window.addEventListener(type, (e) => {
      if (!panel.classList.contains('hidden')) e.stopImmediatePropagation();
    }, true);
  }
})();
