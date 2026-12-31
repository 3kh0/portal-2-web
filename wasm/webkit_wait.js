// webkit loses Atomics.waitAsync wakeups and the waiting threads hang, without it emscripten posts messages
if (/AppleWebKit/.test(navigator.userAgent) && !/Chrome\//.test(navigator.userAgent)) Atomics.waitAsync = undefined;
