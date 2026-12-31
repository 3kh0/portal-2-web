Module['onRuntimeInitialized'] = () => P2Prefetch.boot();

Module['preRun'] = [].concat(Module['preRun'] || [], () => {
	FS.mkdirTree('/portal2/cfg');
	try {
		const config = localStorage.getItem('config');
		if (config) FS.writeFile('/portal2/cfg/config.cfg', config);
	} catch (e) {
		console.warn('could not load settings', e);
	}
	for (const dir of ['/portal2/SAVE', '/portal2/puzzles']) {
		FS.mkdirTree(dir);
		FS.mount(IDBFS, { autoPersist: true }, dir);
	}
	addRunDependency('saves');
	FS.syncfs(true, (err) => {
		if (err) console.error('could not load saved games', err);
		removeRunDependency('saves');
	});
});
