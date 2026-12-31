addToLibrary({
	$P2MapCompile: { worker: null },

	WasmMapCompile_Start__deps: ['$P2MapCompile', '$FS', '$UTF8ToString', '$stringToUTF8'],
	WasmMapCompile_Start__proxy: 'sync',
	// pStatus: compile step, characters printed, error code, done
	WasmMapCompile_Start: (pText, size, pName, pDest, pStatus, pWhy, whySize) => {
		const name = `/sdk_content/maps/${UTF8ToString(pName)}`, dest = UTF8ToString(pDest);
		const game = ['portal2/gameinfo.txt', 'portal2/pak01_dir.vpk', 'update/pak01_dir.vpk', 'portal2_dlc1/pak01_dir.vpk', 'portal2_dlc2/pak01_dir.vpk']
			.map((file) => { try { return ['/' + file, FS.readFile('/' + file)]; } catch {} }).filter(Boolean);
		const threads = ['-threads', String(Math.max(1, Math.min(8, navigator.hardwareConcurrency - 2)))];
		const steps = [
			['vbsp', [...threads, '-entity_limit', '1750', '-game', '/portal2', name + '.vmf']],
			['vvis', [...threads, '-game', '/portal2', name + '.bsp']],
			['vrad', [...threads, '-final', '-staticproppolys', '-staticproplighting', '-textureshadows', '-hdr', '-game', '/portal2', name + '.bsp']],
		];
		const set = (field, value) => Atomics.store(HEAP32, (pStatus >> 2) + field, value);
		const run = (step, files) => {
			const [tool, args] = steps[step], started = performance.now();
			const worker = P2MapCompile.worker = new Worker(`/wasm/map_tool.js?${tool}`);
			let log = '';
			const fail = (code) => {
				console.warn(`[${tool}] failed with ${code}\n${log.slice(-4000)}`);
				worker.terminate();
				const lines = log.split('\n').map((line) => line.trim()).filter((line) => /error|exceeded|overflow|abort|out of memory|out of bounds|unreachable|MAX_/i.test(line));
				stringToUTF8((lines.at(-1) ?? `exit code ${code}`).replace(/^[*\s]+|[*\s]+$/g, ''), pWhy, whySize);
				set(2, code);
				set(3, 1);
			};
			set(1, 0);
			set(0, step + 2);
			worker.onerror = (e) => { log += e.message; fail(1); };
			worker.onmessage = ({ data }) => {
				if (data.text) {
					log += data.text;
					set(1, log.length);
					return;
				}
				if (data.code) return fail(data.code);
				worker.terminate();
				console.log(`[${tool}] done in ${((performance.now() - started) / 1000).toFixed(1)}s`);
				if (step + 1 < steps.length)
					return run(step + 1, [[name + '.bsp', data.map], ...(data.extra ? [[name + '.prt', data.extra]] : [])]);
				FS.mkdirTree(dest.slice(0, dest.lastIndexOf('/')));
				FS.writeFile(dest, data.map);
				set(3, 1);
			};
			worker.postMessage({ args, files: [...game, ...files], output: name + '.bsp' });
		};
		run(0, [[name + '.vmf', HEAPU8.slice(pText, pText + size)]]);
	},

	WasmMapCompile_Cancel__deps: ['$P2MapCompile'],
	WasmMapCompile_Cancel__proxy: 'sync',
	WasmMapCompile_Cancel: () => P2MapCompile.worker?.terminate(),
});
