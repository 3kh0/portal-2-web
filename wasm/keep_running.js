if (typeof importScripts === 'function' && self.requestAnimationFrame) {
	const nextFrame = self.requestAnimationFrame.bind(self);
	let hidden = false;
	self.requestAnimationFrame = (callback) => {
		if (!self.p2KeepRunning) return nextFrame(callback);
		let done = false;
		const run = (time, late) => {
			if (done) return;
			done = true;
			hidden = late;
			clearTimeout(timer);
			callback(time);
		};
		const timer = setTimeout(() => run(performance.now(), true), hidden ? 16 : 250);
		return nextFrame((time) => run(time, false));
	};
}
