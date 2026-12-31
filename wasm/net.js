(() => {
  const encoder = new TextEncoder();
  const stored = (area, key) => { try { return area.getItem(key) || ''; } catch { return ''; } };
  const store = (area, key, value) => { try { area.setItem(key, value); } catch {} };

  const me = { id: '', name: '' };
  const people = new Map();
  const peers = new Map();
  const calls = new Map();
  const listeners = new Set();
  const tab = Math.random().toString(36).slice(2);
  let key = '';
  let ws = null;
  let online = false;
  let retry = 500;
  let ice = [];
  let lobbies = new Map();
  let goneTimer = 0;
  let stopped = false;
  let panelOpen = false;
  let message = '';

  const changed = () => { for (const listener of listeners) listener(); };

  function toGame(...fields) {
    const text = fields.map((f) => String(f ?? '').replaceAll('\x1f', ' ')).join('\x1f');
    window.Module?.steamReply?.(0, 1, encoder.encode(text));
  }

  const ready = (async () => {
    key = stored(sessionStorage, 'key') || crypto.randomUUID();
    store(sessionStorage, 'key', key);
    const sum = await crypto.subtle.digest('SHA-256', encoder.encode(key));
    const number = new DataView(sum).getUint32(0, true) & 0x0fffffff;
    me.id = String((0x01100001n << 32n) + 0xF0000000n + BigInt(number));
    me.name = stored(localStorage, 'name') || `Test Subject ${me.id.slice(-4)}`;
    people.set(me.id, me);
  })();

  function send(message) {
    if (ws?.readyState !== WebSocket.OPEN) return false;
    ws.send(typeof message === 'object' && !(message instanceof Uint8Array) ? JSON.stringify(message) : message);
    return true;
  }

  const connected = () => online && ws?.readyState === WebSocket.OPEN;

  // an invite link makes the game join before a distant server has answered
  function whenConnected(go) {
    if (connected() || stopped) return go();
    const done = () => {
      clearTimeout(timer);
      listeners.delete(check);
      go();
    };
    const check = () => { if (connected() || stopped) done(); };
    const timer = setTimeout(done, 10000);
    listeners.add(check);
  }

  function ask(message, call) {
    return new Promise((resolve, reject) => whenConnected(() => {
      if (!connected() || !send({ ...message, call })) reject(new Error('not connected to the server'));
      else calls.set(call, { resolve, reject });
    }));
  }

  function lost() {
    for (const { reject } of calls.values()) reject(new Error('the connection to the server was lost'));
    calls.clear();
    for (const id of [...peers.keys()]) hangUp(id);
    lobbies.clear();
    toGame('offline');
    changed();
  }

  async function connect() {
    await ready;
    if (stopped) return;
    const socket = new WebSocket(`${location.protocol === 'https:' ? 'wss' : 'ws'}://${location.host}/net`);
    socket.binaryType = 'arraybuffer';
    ws = socket;
    socket.onopen = () => send({ key, name: me.name, tab });
    socket.onmessage = ({ data }) => {
      if (typeof data === 'string') on(JSON.parse(data));
      else window.Module?.netPacket?.(new Uint8Array(data));
    };
    socket.onclose = ({ code }) => {
      if (ws !== socket) return;
      if (code === 4001) {
        stopped = true;
        store(sessionStorage, 'key', '');
        notice('Could not connect to the other players. Reload the page to try again.');
      }
      ws = null;
      if (online && !goneTimer) goneTimer = setTimeout(() => { online = false; goneTimer = 0; lost(); }, 18000);
      if (stopped) return;
      setTimeout(connect, retry);
      retry = Math.min(retry * 2, 15000);
    };
  }

  const handlers = {
    welcome(m) {
      retry = 500;
      ice = m.ice || [];
      if (m.name !== me.name) handlers.name(m);
      clearTimeout(goneTimer);
      goneTimer = 0;
      if (online && lobbies.size && [...lobbies.keys()].some((id) => !m.lobbies.includes(id))) lost();
      if (!online || !lobbies.size) toGame('online');
      online = true;
      changed();
    },
    name(m) {
      me.name = m.name;
      store(localStorage, 'name', m.name);
      toGame('persona', me.id);
      changed();
    },
    elsewhere() {
      stopped = true;
      online = false;
      lost();
      notice('You are playing in another window now.');
    },
    created(m) {
      const call = calls.get(m.call);
      calls.delete(m.call);
      if (m.lobby) call?.resolve(m.lobby);
      else call?.reject(new Error('the server did not open a lobby'));
    },
    lobby(m) {
      remember(m);
      if (m.members.some(({ id }) => id === me.id)) {
        lobbies.set(m.lobby, m);
        keepPeers();
        const { 'game:state': state, 'game:mode': mode, 'game:mp_coop_start': played } = m.data;
        if (state === 'lobby') window.Module?.preloadMap?.(mode === 'coop_challenge' || Number(played) ? 'mp_coop_lobby_3' : 'mp_coop_start');
        changed();
      }
      gameLobby(m);
    },
    nolobby(m) { toGame('nolobby', m.lobby); },
    entered(m) { toGame('entered', m.lobby, m.code); },
    member(m) {
      toGame('member', m.lobby, m.id, m.change);
      notice(`${nameOf(m.id)} ${m.change === 1 ? 'joined' : 'left'}.`);
    },
    chat(m) { toGame('chat', m.lobby, m.from, m.body); },
    listed(m) {
      for (const lobby of m.lobbies) {
        remember(lobby);
        gameLobby(lobby);
      }
      calls.get(m.call)?.resolve(m.lobbies.map(({ lobby }) => lobby).join('\x1f'));
      calls.delete(m.call);
    },
    signal(m) { onSignal(m.from, m.data); },
  };
  const on = (m) => handlers[m.t]?.(m);

  function gameLobby(m) {
    toGame('lobby', m.lobby, m.owner, m.max, m.members.map(({ id }) => id).join(','), ...Object.entries(m.data).flat());
  }

  function meet(person) {
    const known = people.get(person.id);
    if (person.id === me.id) return;
    people.set(person.id, person);
    if (known && known.name !== person.name) toGame('persona', person.id);
  }
  const remember = (lobby) => lobby.members.forEach(meet);
  const nameOf = (id) => people.get(id)?.name || 'Someone';

  // the last 30 bits of a lobby are all that differs, 6 letters that are hard to mix up
  const letters = '0123456789ABCDEFGHJKMNPQRSTVWXYZ';
  const lobbyBase = 0x018400000000n << 16n;
  function toCode(lobby) {
    let number = Number(BigInt(lobby) & 0x3fffffffn);
    let code = '';
    for (let i = 0; i < 6; i++, number = Math.floor(number / 32)) code = letters[number % 32] + code;
    return code;
  }
  function toLobby(text) {
    const code = (/[?&]join=([^&#]+)/.exec(text)?.[1] ?? text).toUpperCase().replace(/[\s-]/g, '').replace(/O/g, '0').replace(/[IL]/g, '1');
    if (code.length !== 6 || [...code].some((c) => !letters.includes(c))) return '';
    return String(lobbyBase + BigInt([...code].reduce((n, c) => n * 32 + letters.indexOf(c), 0)));
  }

  // direct connections: late packets are dropped there, the server's line has to deliver everything in order
  function keepPeers() {
    const wanted = new Set([...lobbies.values()].flatMap((l) => l.members.map(({ id }) => id)));
    wanted.delete(me.id);
    for (const id of [...peers.keys()]) if (!wanted.has(id)) hangUp(id);
    // one side calls, or both would
    for (const id of wanted) if (!peers.has(id) && canCall() && BigInt(me.id) < BigInt(id)) call(id);
  }

  const canCall = () => ice.length > 0 && 'RTCPeerConnection' in window;

  function hangUp(id) {
    const peer = peers.get(id);
    peers.delete(id);
    peer?.rtc.close();
  }

  function newPeer(id) {
    hangUp(id);
    const rtc = new RTCPeerConnection({ iceServers: [{ urls: ice }] });
    const peer = { rtc, channel: null, waiting: [] };
    peers.set(id, peer);
    rtc.onicecandidate = ({ candidate }) => { if (candidate) send({ t: 'signal', to: id, data: { candidate } }); };
    rtc.onconnectionstatechange = () => {
      changed();
      if (rtc.connectionState === 'failed' && peers.get(id) === peer) {
        hangUp(id);
        setTimeout(keepPeers, 10000);
      }
    };
    return peer;
  }

  function useChannel(id, peer, channel) {
    channel.binaryType = 'arraybuffer';
    peer.channel = channel;
    const sender = new Uint8Array(new BigUint64Array([BigInt(id)]).buffer);
    channel.onmessage = ({ data }) => {
      const packet = new Uint8Array(data);
      if (packet.length <= 10) return;
      packet.set(sender);
      window.Module?.netPacket?.(packet);
    };
    channel.onopen = channel.onclose = changed;
  }

  async function call(id) {
    const peer = newPeer(id);
    useChannel(id, peer, peer.rtc.createDataChannel('game', { ordered: false, maxRetransmits: 0 }));
    await peer.rtc.setLocalDescription();
    send({ t: 'signal', to: id, data: { description: peer.rtc.localDescription } });
  }

  async function onSignal(id, { description, candidate }) {
    try {
      let peer = peers.get(id);
      if (description?.type === 'offer' && canCall()) {
        peer = newPeer(id);
        peer.rtc.ondatachannel = ({ channel }) => useChannel(id, peer, channel);
      }
      if (!peer) return;
      if (description) {
        await peer.rtc.setRemoteDescription(description);
        for (const early of peer.waiting.splice(0)) await peer.rtc.addIceCandidate(early);
        if (description.type === 'offer') {
          await peer.rtc.setLocalDescription();
          send({ t: 'signal', to: id, data: { description: peer.rtc.localDescription } });
        }
      } else if (peer.rtc.remoteDescription) {
        await peer.rtc.addIceCandidate(candidate);
      } else {
        peer.waiting.push(candidate);
      }
    } catch (e) {
      console.warn('no direct connection, playing through the server', e);
    }
  }

  // starts with the id it is for, a channel and whether it has to arrive
  function sendPacket(packet) {
    const id = new BigUint64Array(packet.slice(0, 8).buffer)[0];
    const channel = peers.get(String(id))?.channel;
    if (!packet[9] && channel?.readyState === 'open') {
      if (channel.bufferedAmount < 65536) channel.send(packet);
    } else {
      send(packet);
    }
  }

  const split = (arg) => arg.split('\x1f');
  const toMap = (list) => {
    const map = {};
    for (let i = 0; i + 1 < list.length; i += 2) map[list[i]] = list[i + 1];
    return map;
  };
  const requests = {
    lobbycreate: (arg, call) => {
      const [type, max] = split(arg).map(Number);
      return ask({ t: 'create', type, max }, call);
    },
    lobbyjoin: (lobby) => whenConnected(() => { if (!connected() || !send({ t: 'join', lobby })) toGame('entered', lobby, 5); }),
    lobbyleave: (lobby) => {
      lobbies.delete(lobby);
      keepPeers();
      changed();
      send({ t: 'leave', lobby });
    },
    lobbyget: (lobby) => whenConnected(() => { if (!connected() || !send({ t: 'get', lobby })) toGame('nolobby', lobby); }),
    lobbydata: (arg) => {
      const [lobby, ...data] = split(arg);
      send({ t: 'data', lobby, set: toMap(data) });
    },
    lobbymemberdata: (arg) => {
      const [lobby, ...data] = split(arg);
      send({ t: 'memberdata', lobby, set: toMap(data) });
    },
    lobbychat: (arg) => {
      const [lobby, body] = split(arg);
      send({ t: 'chat', lobby, body });
    },
    lobbyset: (arg) => {
      const [t, lobby, value] = split(arg);
      send({ t, lobby, ...(t === 'owner' ? { to: value } : t === 'joinable' ? { on: value === '1' } : t === 'type' ? { type: Number(value) } : { max: Number(value) }) });
    },
    lobbylist: (arg, call) => {
      const [slots, ...list] = split(arg);
      const filters = [];
      for (let i = 0; i + 3 < list.length; i += 4) filters.push({ key: list[i], value: list[i + 1], num: list[i + 2] === '1', cmp: Number(list[i + 3]) });
      return ask({ t: 'list', slots: Number(slots), filters }, call);
    },
    playerspanel: () => copyLink(),
    copylink: () => copyLink(),
    playonline: (open) => { panelOpen = open === '1'; say(''); },
    playername: (name) => { if (name.trim() && name !== me.name) send({ t: 'name', name }); },
    joincode: (text) => {
      const to = toLobby(text);
      if (!to) say('Codes have 6 letters and numbers.');
      else if (lobbies.has(to)) say('That is your own code.');
      else toGame('join', to, 0);
    },
  };

  const notices = document.getElementById('notices');

  function notice(text) {
    const box = Object.assign(document.createElement('div'), { className: 'notice', textContent: text });
    notices.append(box);
    setTimeout(() => box.remove(), 5000);
  }

  const myCode = () => lobbies.size ? toCode([...lobbies.keys()][0]) : '';
  const myLink = () => `${location.origin}/?join=${myCode()}`;

  function render() {
    if (!panelOpen) return;
    const code = online ? myCode() : '';
    const others = [...lobbies.values()].flatMap(({ members }) => members).filter(({ id }) => id !== me.id);
    const text = !online ? 'Not connected to the server, trying again.'
      : message || others.map(({ name }) => `${name} is here.`).join(' ');
    window.Module?.ccall?.('p2wasm_lobby', null, ['string', 'string', 'string', 'string'], [me.name, code && myLink(), code, text]);
  }

  function say(text) {
    message = text;
    render();
  }

  async function copyLink() {
    if (!myCode()) return;
    try {
      await navigator.clipboard.writeText(myLink());
      if (panelOpen) say('Link copied.');
      else notice(`Link copied: ${myLink()}`);
    } catch {
      if (panelOpen) say('The browser did not allow copying, tell them the code instead.');
      else notice(`Your link: ${myLink()}`);
    }
  }

  // sdl would swallow the key before the browser pastes
  window.addEventListener('keydown', (e) => {
    if (panelOpen && (e.ctrlKey || e.metaKey) && e.code === 'KeyV') e.stopImmediatePropagation();
  }, true);
  window.addEventListener('paste', (e) => {
    const text = e.clipboardData?.getData('text/plain').trim();
    if (!panelOpen || !text || e.target.closest?.('input')) return;
    window.Module?.ccall?.('p2wasm_paste', null, ['string'], [text]);
  });
  listeners.add(render);

  window.p2net = { me, people, requests, ready, toLobby, connect, sendPacket, peers, get online() { return online; } };
})();
