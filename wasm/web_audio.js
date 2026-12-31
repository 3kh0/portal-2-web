addToLibrary({
	$P2Audio: {
		context: null,
		node: null,
		resume: () => P2Audio.context?.resume(),
		processor: `
registerProcessor('p2-ring', class extends AudioWorkletProcessor {
	constructor({ processorOptions }) {
		super();
		Object.assign(this, processorOptions);
		this.running = true;
		this.port.onmessage = () => { this.running = false; };
	}
	process(inputs, [[left, right]]) {
		if (!this.running) return false;
		if (this.i16?.buffer !== this.memory.buffer) {
			this.i16 = new Int16Array(this.memory.buffer);
			this.i32 = new Int32Array(this.memory.buffer);
		}
		let pos = this.i32[this.readPos >> 2];
		for (let i = 0; i < left.length; i++) {
			const s = (this.ring + pos) >> 1;
			left[i] = this.i16[s] / 32768;
			right[i] = this.i16[s + 1] / 32768;
			// a stalled engine goes quiet and does not loop the last buffer
			this.i16[s] = this.i16[s + 1] = 0;
			pos = (pos + 4) % this.ringBytes;
		}
		const partial = this.i32[this.partialBlock >> 2] + left.length * 4;
		Atomics.store(this.i32, this.readPos >> 2, pos);
		Atomics.store(this.i32, this.partialBlock >> 2, partial % this.blockBytes);
		Atomics.add(this.i32, this.blocksPlayed >> 2, Math.floor(partial / this.blockBytes));
		return true;
	}
});`,
	},

	WasmAudio_Open__deps: ['$P2Audio'],
	WasmAudio_Open__proxy: 'sync',
	WasmAudio_Open: (ring, ringBytes, blockBytes, rate, readPos, partialBlock, blocksPlayed) => {
		const context = P2Audio.context = new AudioContext({ sampleRate: rate, latencyHint: 'interactive' });
		for (const event of ['pointerdown', 'keydown']) window.addEventListener(event, P2Audio.resume);
		const url = URL.createObjectURL(new Blob([P2Audio.processor], { type: 'text/javascript' }));
		context.audioWorklet.addModule(url).then(() => {
			if (P2Audio.context !== context) return;
			P2Audio.node = new AudioWorkletNode(context, 'p2-ring', {
				numberOfInputs: 0,
				outputChannelCount: [2],
				processorOptions: { memory: wasmMemory, ring, ringBytes, blockBytes, readPos, partialBlock, blocksPlayed },
			});
			P2Audio.node.connect(context.destination);
		}).catch((e) => console.error('audio worklet failed', e)).finally(() => URL.revokeObjectURL(url));
	},

	WasmAudio_Close__deps: ['$P2Audio'],
	WasmAudio_Close__proxy: 'sync',
	WasmAudio_Close: () => {
		for (const event of ['pointerdown', 'keydown']) window.removeEventListener(event, P2Audio.resume);
		P2Audio.node?.port.postMessage('stop');
		P2Audio.context?.close();
		P2Audio.node = P2Audio.context = null;
	},
});
