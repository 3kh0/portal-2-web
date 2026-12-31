
![Portal 2 Web](/wasm/splash.svg)

# Portal 2 Web

This is the actual Source engine compiled to WebAssembly. This is not a remake nor is it some kind of Valve's C++ goes in, a browser tab with Wheatly calling you a fatty comes out.

If you want to take this for a spin, check out the [hosted version](https://portal2web.3kh0.net/).

## what works?

- **Single player.** All 62 story maps load. The next map downloads while you're still playing the current one, so elevator rides aren't not just loading screens.
- **Multiplayer.** Send your friend a link or a 6 letter code. You don't need a Steam account, but you do need a friend which many of yall might have trouble with.
- **The chamber editor.** Build it, compile it, play it, we have the works. Yes the map compiler runs in your browser too.
- **Community chambers.** Browse, queue and play workshop maps at your hearts content. The workshop browser is a bit rough around the edges since its a custom client.
- **The rest of it.** Saves, captions, gestures, the intro movies, the dev console (now with autocomplete), fullscreen, an fps counter.

This was fully tested in Chromium-based browsers and Firefox by a bunch of little nerds. If something breaks, hit up the issues tab.

## how bad was it

The leak didn't have everything, so for the parts that were missing or only existed as useless Windows binaries, they got replaced with stuff that was 99% the way there.

- Physics: since we don't have Havok engine, we roll on [Jolt](https://github.com/jrouwe/JoltPhysics) through a vphysics layer. A bunch of that was stubbed. Turrets couldn't hit you because their bullets didnt work right and the final boss was immune to bombs, but both of those have been fixed!
- Movies: I dont feel like paying for the [Bink SDK](https://www.radgametools.com/bnkmain.htm), so we just roll with a cut down copy of FFmpeg's Bink decoder lmao
- Level editor: that was not includede as part of the leak so we wrote our own
- Steam: a small fake version that lives in the page based on work by [goldberg_emulator](https://gitlab.com/Mr_Goldberg/goldberg_emulator).
- Gestures: the code that picks a response was missing too but thats fixed. You can wave again, the future is now.
- Graphics: everything goes through WebGL 2, which loves to draw nothing and not tell you why because fuck logic

Hell even the credits page had a bug where on anything wider than 16:9 Valve's own math shoved the lyrics into the middle of the screen for some stupid reason. That was fixed too.

## but where are the game files???

Not here don't ask. You need your own copy of Portal 2 (or figure out some other way of obtaining it)

## run it yourself

You need Emscripten (I was rolling with 7.0.5, but newer versions on the same version track should be fine), CMake, Ninja, Go, and a `Portal 2` folder from your own install. Then you can roll with:

```sh
emcmake cmake -S . -B build-wasm -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo
ninja -C build-wasm portal2_wasm_client p2vbsp p2vvis p2vrad

cd server
PORT=8766 WEB_DIR=.. ASSETS_DIR="../Portal 2" go run .  #profit?
```

Then open [http://localhost:8766/](http://localhost:8766/) and you are off to the races.

The hosted version hosts the game files on Cloudflare R2, so you don't need to do that yourself. I crushed the game files and chopped them into 1 MB pieces, and dumped in a R2 bucket. If you want to host it yourself, you will want to figure out your own asset pipeline.

## whats what

- `wasm/`: most of the browser stuff. page, file loading, movies, fake Steam, chamber editor is all here.
- `server/`: small Go server. hands out the page, helps co-op players find each other, fetches workshop maps on the fly.
- `thirdparty/`: Jolt, the Bink decoder and other borrowed parts that make this puppy fly.
- Everything else is the leaked tree with fixes and other monkey patches on top. If you are so inclined you can `diff` this tree with the original leak and see what was changed.

## thanks

this was far from a solo effort and so many epic people helped out where possible.

- big thanks to the portal modding community for helping with the chamber editor and workshop integration, and for breaking the game in unexpected ways that helped us fix it
- also thanks to a few members of the speedrunning community for nitpicking the physics engine and getting it close to havok
- [goldberg_emulator](https://gitlab.com/Mr_Goldberg/goldberg_emulator) for the references on how to tap into a few steam online features.
- [cs.rin.ru](https://cs.rin.ru/forum/index.php) thanks for the select few people who helped working around various valve jank and general advice

## the sauce

The source comes from a link in [a Reddit post by u/D4rkNFS on r/Portal](https://www.reddit.com/r/Portal/comments/1y95i9j/portal_2_source_code_leak/). The comments say someone dropped a GoFile link to an archive named `portal2_src` in a Discord server. Gabe Follower [posted about it on Twitter](https://x.com/gabefollower/status/2127367988990919013) with screenshots, and the file sizes and contents in them match this tree 1 to 1. Nobody can prove it's 100% legit, but it compiles and it's Portal 2, so draw your own conclusions.

If you just want the untouched leak without any of this on top, that's at [`3kh0/portal-2`](https://github.com/3kh0/portal-2).

## legal mumbo jumbo

Portal 2, the Source engine and all the original code and assets belong to Valve and their respective authors. This is an unofficial, educational project and has nothing to do with Valve. Existing copyright and license notices are still in place. This project makes no money for me. Buy the game if you like it, it's like two bucks on sale broke ass.
