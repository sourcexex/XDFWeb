"""
把 assets/logo.png 转成 src/logo.cpp（C 字节数组）。

改了头像之后重新跑一次即可：

    python tools/gen_logo.py

生成的文件由固件直接编译进 flash，通过 GET /logo.png 提供。
"""

import os
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SRC_PNG = os.path.join(ROOT, "assets", "logo.png")
OUT_CPP = os.path.join(ROOT, "src", "logo.cpp")


def main() -> int:
    if not os.path.exists(SRC_PNG):
        print(f"找不到 {SRC_PNG}")
        return 1

    data = open(SRC_PNG, "rb").read()
    lines = []
    for i in range(0, len(data), 16):
        lines.append("    " + ",".join("0x%02x" % b for b in data[i:i + 16]) + ",")

    out = (
        "/* 由 tools/gen_logo.py 从 assets/logo.png 生成，勿手改 */\n"
        '#include "logo.h"\n\n'
        f"const unsigned int LOGO_PNG_LEN = {len(data)};\n\n"
        "const unsigned char LOGO_PNG[] = {\n"
        + "\n".join(lines)
        + "\n};\n"
    )

    with open(OUT_CPP, "w", encoding="utf-8", newline="\n") as f:
        f.write(out)

    print(f"{len(data)} 字节 -> {OUT_CPP}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
