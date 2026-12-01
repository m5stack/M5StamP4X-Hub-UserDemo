#!/usr/bin/env python3
"""Pack hub-web/dist into a gzipped C++ asset table."""

import gzip
import pathlib
import sys

ROOT = pathlib.Path(__file__).resolve().parents[2]
DIST = ROOT / "hub-web" / "dist"
OUT = ROOT / "hub-firmware" / "main" / "web" / "web_assets_gen.cpp"

TYPES = {
    ".html": "text/html; charset=utf-8",
    ".js": "text/javascript",
    ".css": "text/css",
    ".svg": "image/svg+xml",
    ".webp": "image/webp",
    ".png": "image/png",
    ".jpg": "image/jpeg",
    ".json": "application/json",
    ".ico": "image/x-icon",
    ".bin": "application/octet-stream",
    ".woff2": "font/woff2",
}


def main() -> int:
    if not DIST.exists():
        print("hub-web/dist is missing", file=sys.stderr)
        return 1
    files = [path for path in DIST.rglob("*") if path.is_file()]
    chunks = [
        '#include "web_assets.hpp"\n',
        "#include <cstring>\n",
        "namespace hub {\nnamespace {\n",
    ]
    entries = []
    for index, path in enumerate(sorted(files)):
        rel = "/" + path.relative_to(DIST).as_posix()
        payload = gzip.compress(path.read_bytes(), mtime=0)
        name = f"kAsset{index}"
        hex_bytes = ", ".join(str(byte) for byte in payload)
        chunks.append(f"constexpr unsigned char {name}[] = {{{hex_bytes}}};\n")
        kind = TYPES.get(path.suffix.lower(), "application/octet-stream")
        entries.append(f'    {{"{rel}", {name}, sizeof({name}), "{kind}", true}},')
        if rel == "/index.html":
            entries.append(f'    {{"/", {name}, sizeof({name}), "{kind}", true}},')
    chunks.append("const WebAsset kAssets[] = {\n" + "\n".join(entries) + "\n};\n}  // namespace\n\n")
    chunks.append(
        "const WebAsset* findWebAsset(const char* path) {\n"
        "    if (path == nullptr || path[0] == '\\0') path = \"/\";\n"
        "    for (const WebAsset& asset : kAssets) {\n"
        "        if (std::strcmp(asset.path, path) == 0) return &asset;\n"
        "    }\n"
        "    return nullptr;\n"
        "}\n}  // namespace hub\n"
    )
    OUT.write_text("".join(chunks))
    print(f"packed {len(files)} files into {OUT}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
