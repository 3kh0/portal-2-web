#!/usr/bin/env python3
# this writes a clang vfs overlay that finds the headers in any case: the source was written on windows for old times sake - zssy
import json
import os
import sys

root, out = sys.argv[1], sys.argv[2]
SKIP = {".git", "Portal 2", "lib", "server"}
dirs = []
for path, names, files in os.walk(root):
    if path == root:
        names[:] = [n for n in names if n not in SKIP and not n.startswith("build")]
    headers = [f for f in files if os.path.splitext(f)[1].lower() in (".h", ".hpp", ".inl", ".inc", ".cpp", ".c", ".def")]
    if headers:
        dirs.append({"name": path, "type": "directory", "contents": [
            {"name": f, "type": "file", "external-contents": os.path.join(path, f)} for f in headers]})
json.dump({"version": 0, "case-sensitive": "false", "use-external-names": True, "roots": dirs}, open(out, "w"))
