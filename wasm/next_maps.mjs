// node next_maps.mjs URL "Portal 2 folder", needs playwright and a running server
import fs from 'fs';
import { chromium } from 'playwright';

const [url, game] = process.argv.slice(2), browsers = 4;
const script = fs.readFileSync(`${game}/update/scripts/vscripts/transitions/sp_transition_list.nut`, 'latin1');
const order = [...script.slice(script.indexOf('MapPlayOrder<-')).split(']')[0].matchAll(/^\s*"(sp_\w+)"/gm)].map((m) => m[1]);
const coop = [...new Set(['portal2', 'portal2_dlc1', 'portal2_dlc2'].flatMap((dir) => fs.readdirSync(`${game}/${dir}/maps`)).filter((name) => /^mp_coop_\w+\.bsp$/.test(name)).map((name) => name.slice(0, -4)))];
const hook = `if (typeof XMLHttpRequest !== 'undefined') {
	const { open, send } = XMLHttpRequest.prototype;
	XMLHttpRequest.prototype.open = function (method, url, ...rest) { this.asked = url; return open.call(this, method, url, ...rest); };
	XMLHttpRequest.prototype.send = function (...args) { send.apply(this, args); if (this.status === 200) console.log('ASKED ' + this.asked); };
}\n`;
const reads = {}, boot = new Set();

async function visit(maps) {
	const browser = await chromium.launch({ executablePath: process.env.CHROME, args: ['--mute-audio', ...(process.platform === 'darwin' ? ['--use-angle=metal'] : [])] });
	const page = await browser.newPage({ viewport: { width: 1280, height: 720 } });
	await page.addInitScript(() => localStorage.setItem('introSeen', '1'));
	await page.route(/portal2_wasm_client\.js/, async (route) => {
		const response = await route.fetch();
		await route.fulfill({ response, body: hook + await response.text() });
	});
	await page.route(/next_maps\.json/, (route) => route.fulfill({ json: { boot: [], next: {}, maps: {}, files: [] } }));
	let asked = [], started;
	const atStart = asked;
	page.on('console', (message) => {
		const text = message.text();
		if (text.startsWith('ASKED ')) asked?.push(text.slice(6));
		if (/NO GAME SESSION/.test(text)) started?.();
	});
	const run = (command) => page.evaluate((command) => Module.ccall('p2wasm_exec', null, ['string'], [command]), command);
	const change = async (command, map) => {
		asked = reads[map] = [];
		const done = new Promise((resolve, reject) => { started = resolve; setTimeout(() => reject(new Error(`${map} did not start`)), 40000); });
		await run(`${command} ${map}`);
		await done;
		await page.waitForTimeout(5000);
	};
	await page.goto(url);
	await page.waitForFunction(() => p2net.online);
	await page.waitForTimeout(3000);
	for (const url of atStart) boot.add(decodeURIComponent(url.replace(/^\/game\//, '')));
	boot.delete('files.json');
	await change('map', maps[0]);
	if (maps.length > 1 && maps[0] !== order[0]) delete reads[maps[0]];
	for (const map of maps.slice(1)) {
		await change('changelevel', map);
		console.log(map, reads[map].length);
	}
	await browser.close();
}

const share = Math.ceil((order.length - 1) / browsers);
await Promise.all(Array.from({ length: browsers }, (_, i) => visit(order.slice(i * share, (i + 1) * share + 1))));
const left = [...coop];
await Promise.all(Array.from({ length: browsers }, async () => {
	for (let map; (map = left.shift());) await visit([map]);
}));

const sizes = await (await fetch(new URL('/game/files.json', url))).json();
const files = [], next = {}, maps = {};
[...order, ...coop].forEach((map, i) => {
	if (i && i < order.length) next[order[i - 1]] = map;
	const parts = new Map(), whole = new Set();
	for (const asked of reads[map]) {
		const [, path, piece] = asked.match(/^\/game\/(.+)\/(\d+)$/) ?? [];
		if (!path) continue;
		const file = decodeURIComponent(path), from = piece * 1048576, to = from + 1048575;
		if (!/_\d{3}\.vpk$|\.bik$/.test(file)) { whole.add(file); continue; }
		if (!files.includes(file)) files.push(file);
		const index = files.indexOf(file), size = sizes[file];
		if (!parts.has(index)) parts.set(index, []);
		parts.get(index).push([from, Math.min(to + 1, size)]);
	}
	maps[map] = {
		files: [...whole],
		parts: [...parts].map(([index, ranges]) => {
			const merged = [];
			for (const [from, to] of ranges.sort((a, b) => a[0] - b[0])) {
				const last = merged.at(-1);
				if (last && from <= last[1] + 32768) last[1] = Math.max(last[1], to);
				else merged.push([from, to]);
			}
			return [index, ...merged.flatMap(([from, to]) => [from, to - from])];
		}),
	};
});
const all = Object.values(maps).map((map) => map.parts.reduce((sum, [, ...p]) => sum + p.reduce((s, x, i) => s + (i % 2 ? x : 0), 0), 0) / 1048576);
console.log(`${all.length} maps, ${Math.min(...all).toFixed()} to ${Math.max(...all).toFixed()} MB`);
fs.writeFileSync(new URL('next_maps.json', import.meta.url), JSON.stringify({ boot: [...boot], files, next, maps }).replaceAll('},"', '},\n"') + '\n');
