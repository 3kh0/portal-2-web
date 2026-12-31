const tool = location.search.slice(1);
importScripts(`/build-wasm/p2${tool}.js`);

if (!self.name.startsWith('em-pthread')) onmessage = ({ data: { args, files, output } }) => {
	let text = [], sent = 0;
	const flush = () => {
		if (text.length) postMessage({ text: String.fromCharCode(...text) });
		text = [];
		sent = performance.now();
	};
	const put = (c) => {
		if (c === null) return;
		text.push(c & 255);
		if (c === 10 || text.length > 4000 || performance.now() - sent > 100) flush();
	};
	let FS;
	const finish = (code) => {
		flush();
		let map = null;
		try { map = FS.readFile(output); } catch {}
		let extra = null;
		try { extra = FS.readFile(output.replace('.bsp', '.prt')); } catch {}
		postMessage({ code: code || (map ? 0 : 1), map, extra });
	};
	p2tool({
		locateFile: (name) => `/build-wasm/${name}`,
		thisProgram: `/bin/${tool}`,
		stdout: put,
		stderr: put,
		onExit: finish,
		onAbort: (why) => {
			text.push(...new TextEncoder().encode(`\nAborted: ${why}\n`));
			finish(1);
		},
	}).then((module) => {
		FS = module.FS;
		for (const [name, data] of files) {
			FS.mkdirTree(name.slice(0, name.lastIndexOf('/')));
			FS.writeFile(name, data);
		}
		FS.writeFile('/portal2/GameInfo.txt', FS.readFile('/portal2/gameinfo.txt'));
		module.callMain(args);
	}).catch((e) => {
		if (e?.name !== 'ExitStatus') {
			console.error(tool, e);
			text.push(...new TextEncoder().encode(`\nAborted: ${e?.message ?? e}\n`));
			finish(1);
		}
	});
};
