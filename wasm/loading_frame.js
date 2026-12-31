addToLibrary({
  js_show_loading_frame__deps: ['$GL', '$PThread'],
  js_show_loading_frame__proxy: 'none',
  js_show_loading_frame: () => {
    const frame = GL.currentContext?.GLctx.canvas.transferToImageBitmap?.();
    if (frame) postMessage({ cmd: CMD_CALL_HANDLER, handler: 'onLoadingFrame', args: [frame] }, [frame]);
  },
  js_hide_loading_frame__proxy: 'none',
  js_hide_loading_frame: () => postMessage({ cmd: CMD_CALL_HANDLER, handler: 'onLoadingFrame', args: [null] }),
});
