addToLibrary({
	$P2Prefetch: {
		run: 0,
		maps: new Set(),
		current: null,
		target: null,
		boot() {
			for (const { file, n, size, data } of Module.bootPieces ?? []) {
				const entry = withStackSave(() => _WasmPrefetch_Begin(stringToUTF8OnStack(file), n * 1048576, size));
				if (!entry) continue;
				data.then((buffer) => {
					const ok = buffer?.byteLength === size;
					if (ok) HEAPU8.set(new Uint8Array(buffer), _WasmPrefetch_Data(entry));
					_WasmPrefetch_End(entry, ok);
				});
			}
			delete Module.bootPieces;
			Module.preloadMap = (map) => P2Prefetch.start(map, true);
		},
		async start(map, loading) {
			if (loading ? map === P2Prefetch.target || map === P2Prefetch.current : map === P2Prefetch.current && P2Prefetch.target) return;
			if (!loading) P2Prefetch.current = map;
			const run = ++P2Prefetch.run, stale = () => run !== P2Prefetch.run;
			P2Prefetch.target = loading ? map : null;
			const list = await (P2Prefetch.list ??= fetch('/wasm/next_maps.json').then((r) => r.json()).catch(() => null));
			if (!loading) await new Promise((done) => setTimeout(done, 3000));
			if (stale()) return;
			const target = P2Prefetch.target = loading ? map : list?.next[map];
			_WasmPrefetch_Clear();
			for (const file of P2Prefetch.maps) {
				if (loading || file.endsWith(`/${map}.bsp`)) continue;
				P2Prefetch.maps.delete(file);
				if (FS.analyzePath(file).exists) FS.unlink(file);
			}
			const next = list?.maps[target];
			if (!next) return;
			const base = Module.assetsBase || '/game/', pieceSize = 1048576;
			const sizes = await (P2Prefetch.sizes ??= fetch(`${base}files.json`, { credentials: 'include' }).then((r) => r.json()).catch(() => ({})));
			if (stale()) return;
			const jobs = next.files.filter((file) => sizes[file.toLowerCase()]).map((file) => ({ file }));
			for (const [index, ...parts] of next.parts) {
				const file = list.files[index], total = sizes[file.toLowerCase()] ?? 0, wantedPieces = new Set();
				for (let i = 0; i < parts.length; i += 2) {
					for (let n = Math.floor(parts[i] / pieceSize); n * pieceSize < Math.min(total, parts[i] + parts[i + 1]); n++) wantedPieces.add(n);
				}
				for (const n of wantedPieces) jobs.push({ file, from: n * pieceSize, size: Math.min(pieceSize, total - n * pieceSize) });
			}
			let busy = 0;
			const queue = [];
			const piece = async (file, n) => {
				if (busy >= 24) await new Promise((go) => queue.push(go));
				else busy++;
				try {
					const res = await fetch(`${base}${file.toLowerCase().split('/').map(encodeURIComponent).join('/')}/${n}`, { credentials: 'include', priority: loading ? 'high' : 'low' });
					if (!res.ok) throw new Error(`${file} ${n}: ${res.status}`);
					return new Uint8Array(await res.arrayBuffer());
				} finally {
					if (queue.length) queue.shift()();
					else busy--;
				}
			};
			const whole = async (file) => {
				const data = new Uint8Array(sizes[file.toLowerCase()]);
				await Promise.all(Array.from({ length: Math.ceil(data.length / pieceSize) }, async (_, n) => data.set(await piece(file, n), n * pieceSize)));
				return data;
			};
			// the first map reads 438 MB
			let room = 536870912;
			const wanted = jobs.map((job) => ({ ...job, keep: (room -= job.size ?? 0) >= 0 })).sort((a, b) => b.keep - a.keep);
			const work = async () => {
				for (let job; !stale() && (job = wanted.shift());) {
					const { file, from = 0, size = 0, keep } = job;
					if (!keep) {
						await piece(file, from / pieceSize).catch(() => {});
						continue;
					}
					if (!size && FS.analyzePath('/' + file).exists) continue;
					const entry = withStackSave(() => _WasmPrefetch_Begin(stringToUTF8OnStack(file), from, size));
					if (!entry) continue;
					let ok = false;
					try {
						const data = await (size ? piece(file, from / pieceSize) : whole(file));
						if (size && data.length === size) {
							HEAPU8.set(data, _WasmPrefetch_Data(entry));
							ok = true;
						} else if (!size) {
							if (!FS.analyzePath('/' + file).exists) {
								FS.mkdirTree('/' + file.slice(0, file.lastIndexOf('/')));
								FS.writeFile('/' + file, data);
								if (file.endsWith('.bsp')) P2Prefetch.maps.add('/' + file);
							}
							ok = true;
						}
					} catch {}
					_WasmPrefetch_End(entry, ok);
				}
			};
			await Promise.all(Array.from({ length: 24 }, work));
			if (!stale() && !loading) console.log(`next map ready: ${target}`);
		},
	},
	js_prefetch_next__deps: ['$P2Prefetch', '$FS', '$UTF8ToString', '$stringToUTF8OnStack', '$withStackSave', 'WasmPrefetch_Begin', 'WasmPrefetch_Data', 'WasmPrefetch_End', 'WasmPrefetch_Clear'],
	js_prefetch_next__proxy: 'async',
	js_prefetch_next: (pMap, loading) => { P2Prefetch.start(UTF8ToString(pMap), loading); },
	js_prefetch_first__deps: ['$P2Prefetch', '$FS'],
	js_prefetch_first__proxy: 'async',
	js_prefetch_first: () => {
		const hasSaves = (dir) => FS.readdir(dir).some((name) => name[0] !== '.' && (/\.sav$/i.test(name) || (FS.isDir(FS.stat(`${dir}/${name}`).mode) && hasSaves(`${dir}/${name}`))));
		if (Module.arguments.some((arg) => arg[0] === '+') || navigator.connection?.saveData || hasSaves('/portal2/SAVE')) return;
		P2Prefetch.start('sp_a1_intro1', true);
	},
});
