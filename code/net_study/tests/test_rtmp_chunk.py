#!/usr/bin/env python3
"""RTMP Chunk 拆包器字节级回归测试。

用法: python3 code/net_study/tests/test_rtmp_chunk.py
自动编译 rtmp_chunk.cpp，逐组喂入构造字节，核对输出与退出码。
"""
import pathlib, subprocess, sys, tempfile

ROOT = pathlib.Path(__file__).resolve().parents[3]
SRC = ROOT / "code/net_study/rtmp_chunk.cpp"

SCS4 = [0x02,0,0,0, 0,0,4, 1, 0,0,0,0, 0,0,0,4]  # Set Chunk Size = 4

# (名称, 输入字节, 期望退出码, 期望 stdout 包含的片段列表)
CASES = [
    ("完整单Chunk fmt0",
     [0x06,0,0,0,0,0,5,9,1,0,0,0, 1,2,3,4,5], 0, ["csid=6", "size=5", "ts=0"]),
    ("多Chunk重组 4+4+2",
     SCS4 + [0x06,0,0,0,0,0,10,9,1,0,0,0, 0xAA,0xBB,0xCC,0xDD,
             0xC6,0xEE,0xFF,0x11,0x22, 0xC6,0x33,0x44], 0, ["size=10"]),
    ("fmt1/2/3 继承 ts 0-33-66-99",
     [0x06,0,0,0,0,0,5,9,1,0,0,0, 1,2,3,4,5,
      0x46,0,0,33,0,0,3,8, 10,11,12,
      0x86,0,0,33, 13,14,15,
      0xC6, 16,17,18], 0, ["ts=33", "ts=66", "ts=99"]),
    ("扩展csid 70",
     [0x00,6, 0,0,0,0,0,2,9,1,0,0,0, 0xAA,0xBB], 0, ["csid=70"]),
    ("扩展csid 320",
     [0x01,0,1, 0,0,0,0,0,2,9,1,0,0,0, 0xAA,0xBB], 0, ["csid=320"]),
    ("扩展时间戳 65536",
     [0x06,0xFF,0xFF,0xFF,0,0,2,9,1,0,0,0, 0,1,0,0, 0xAA,0xBB], 0, ["ts=65536"]),
    ("多路交错 csid6/7",
     SCS4 + [0x06,0,0,0,0,0,6,9,1,0,0,0, 1,2,3,4,
             0x07,0,0,0,0,0,2,8,1,0,0,0, 9,9,
             0xC6, 5,6], 0, ["csid=7", "csid=6"]),
    ("payload截断应报错",
     [0x06,0,0,0,0,0,5,9,1,0,0,0, 1,2], 1, []),
    ("header截断应报错",
     [0x06,0,0,0], 1, []),
    ("续块缺失应报错",
     SCS4 + [0x06,0,0,0,0,0,10,9,1,0,0,0, 1,2,3,4], 1, []),
    ("chunk size=0 应拒绝",
     [0x02,0,0,0,0,0,4,1,0,0,0,0, 0,0,0,0], 1, []),
    ("chunk size最高位为1应拒绝",
     [0x02,0,0,0,0,0,4,1,0,0,0,0, 0x80,0,0,4], 1, []),
    ("首条fmt3应拒绝", [0xC6,1,2,3], 1, []),
    ("首条fmt1应拒绝", [0x46,0,0,33,0,0,3,8, 1,2,3], 1, []),
    ("零长度消息",
     [0x06,0,0,0,0,0,0,9,1,0,0,0], 0, ["size=0"]),
    ("拼包中途来新头应报错",
     SCS4 + [0x06,0,0,0,0,0,10,9,1,0,0,0, 1,2,3,4,
             0x06,0,0,0,0,0,2,9,1,0,0,0, 5,6], 1, []),
    ("SetChunkSize不足4字节应报错",
     [0x02,0,0,0,0,0,3,1,0,0,0,0, 0,0,4], 1, []),
    ("三路交错 音频8/视频9/数据18",
     SCS4 + [0x06,0,0,0,0,0,6,9,1,0,0,0, 1,2,3,4,
             0x04,0,0,0,0,0,2,8,1,0,0,0, 9,9,
             0x05,0,0,0,0,0,3,18,1,0,0,0, 7,7,7,
             0xC6, 5,6], 0, ["type=8", "type=18", "type=9"]),
    ("空文件", [], 0, []),
]

def main():
    with tempfile.TemporaryDirectory() as td:
        exe = pathlib.Path(td) / "rtmp_chunk"
        subprocess.run(["g++", "-std=c++17", "-Wall", "-Wextra",
                        str(SRC), "-o", str(exe)], check=True)
        failed = 0
        for name, data, want_code, want_text in CASES:
            sample = pathlib.Path(td) / "sample.bin"
            sample.write_bytes(bytes(data))
            r = subprocess.run([str(exe), str(sample)],
                               capture_output=True, text=True, timeout=5)
            ok = r.returncode == want_code and all(t in r.stdout for t in want_text)
            print(("PASS" if ok else "FAIL"), name,
                  "" if ok else f"(exit={r.returncode} stdout={r.stdout!r} stderr={r.stderr!r})")
            failed += 0 if ok else 1
        print(f"\n{len(CASES) - failed}/{len(CASES)} 通过")
        return 1 if failed else 0

if __name__ == "__main__":
    sys.exit(main())
