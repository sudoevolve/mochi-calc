# -*- coding: utf-8 -*-
"""Mochi Calc 的 MSVC 构建脚本（纯 Python，不依赖 CMake）。

用法：
    python build.py                         # 编译 main.cpp -> JellyCalc.exe
    python build.py scratch/hello.cpp FontTest.exe
"""
import glob
import os
import re
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
KITS_ROOT = r"C:\Program Files (x86)\Windows Kits\10"

# 给 cmd.exe 一份干净环境：Git Bash 的 PATH 里自带 Unix 版 find/sort，会干扰 vcvars 批处理
CLEAN_BASE = {
    "SystemRoot": r"C:\Windows",
    "windir": r"C:\Windows",
    "SystemDrive": "C:",
    "COMSPEC": r"C:\Windows\System32\cmd.exe",
    "PATHEXT": ".COM;.EXE;.BAT;.CMD;.VBS;.VBE;.JS",
    "TEMP": os.environ.get("TEMP") or r"C:\Windows\Temp",
    "TMP": os.environ.get("TMP") or r"C:\Windows\Temp",
    "PATH": r"C:\Windows\System32;C:\Windows;C:\Windows\System32\Wbem",
}


def find_vs_root():
    """找到带有 vcvars64.bat 的最新 Visual Studio。"""
    for pat in (r"C:\Program Files\Microsoft Visual Studio\*\*",
                r"C:\Program Files (x86)\Microsoft Visual Studio\*\*"):
        for d in sorted(glob.glob(pat), reverse=True):
            if os.path.isfile(os.path.join(d, "VC", "Auxiliary", "Build", "vcvars64.bat")):
                return d
    return None


def latest_sdk_version():
    for sub in ("Include", "Lib", "bin"):
        d = os.path.join(KITS_ROOT, sub)
        if os.path.isdir(d):
            vers = [v for v in os.listdir(d) if re.fullmatch(r"10\.\d+\.\d+\.\d+", v)]
            if vers:
                return max(vers)
    return None


def msvc_env():
    """运行 vcvars64.bat 读取环境，再补齐 Windows SDK 的头文件和库路径。"""
    vs_root = find_vs_root()
    if not vs_root:
        raise SystemExit("未找到 Visual Studio，请安装“使用 C++ 的桌面开发”工作负载。")
    vcvars = os.path.join(vs_root, "VC", "Auxiliary", "Build", "vcvars64.bat")
    script = 'call "{}" >nul 2>&1 && set'.format(vcvars)
    proc = subprocess.run(script, shell=True, env=CLEAN_BASE,
                          capture_output=True, text=True, errors="replace", timeout=180)
    env = {}
    for line in proc.stdout.splitlines():
        key, sep, val = line.partition("=")
        if sep and key and re.fullmatch(r"[A-Za-z_][A-Za-z0-9_()]*", key):
            env[key] = val
    if "VCToolsInstallDir" not in env and "VSCMD_ARG_TGT_ARCH" not in env:
        raise SystemExit("vcvars64.bat 未能导出 MSVC 环境。\n" + proc.stdout[-1500:])

    # vcvars 导出的是 "Path"（不是 "PATH"），统一成 PATH 后再补 SDK 工具目录
    old_path = env.pop("Path", env.get("PATH", ""))
    cl_bin = os.path.join(env.get("VCToolsInstallDir", ""), "bin", "Hostx64", "x64")
    env["PATH"] = ";".join([cl_bin, old_path]).strip(";")

    # 某些精简环境里 vcvars 拿不到 SDK 路径，直接从 Windows Kits 目录补齐
    ver = latest_sdk_version()
    if ver:
        sdk_bin = os.path.join(KITS_ROOT, "bin", ver, "x64")
        env["PATH"] = ";".join([env["PATH"], sdk_bin]).strip(";")
        add_inc, add_lib = [], []
        for sub in ("ucrt", "shared", "um", "winrt", "cppwinrt"):
            d = os.path.join(KITS_ROOT, "Include", ver, sub)
            if os.path.isdir(d):
                add_inc.append(d)
        for sub in ("ucrt", "um", "cppwinrt"):
            d = os.path.join(KITS_ROOT, "Lib", ver, sub, "x64")
            if os.path.isdir(d):
                add_lib.append(d)
        env["INCLUDE"] = ";".join([env.get("INCLUDE", "")] + add_inc).strip(";")
        env["LIB"] = ";".join([env.get("LIB", "")] + add_lib).strip(";")
    return env


def compile_resource(rc_file, res_file, env):
    """用 Windows SDK 的 rc.exe 把 .rc 编成 .res（里面是内嵌字体）。"""
    ver = latest_sdk_version()
    rc_exe = (os.path.join(KITS_ROOT, "bin", ver, "x64", "rc.exe") if ver else
              os.path.join(os.environ.get("WindowsSdkDir", ""), "bin", "x64", "rc.exe"))
    if not os.path.isfile(rc_exe):
        raise SystemExit("找不到 rc.exe，无法编译资源脚本：{}".format(rc_exe))
    log_path = os.path.join(HERE, "build", "rc.log")
    os.makedirs(os.path.dirname(log_path), exist_ok=True)
    # 工作目录设成项目根：.rc 里写的是 assets\font_subset.ttf 这样的相对路径
    with open(log_path, "wb") as log:
        proc = subprocess.run([rc_exe, "/nologo", "/fo", res_file, os.path.join(HERE, rc_file)],
                              cwd=HERE, env=env, stdout=log, stderr=subprocess.STDOUT)
    if proc.returncode != 0:
        msg = open(log_path, "rb").read().decode("gbk", "replace")
        raise SystemExit("资源编译失败，退出码 {}\n{}".format(proc.returncode, msg))
    return res_file


def main():
    src = sys.argv[1] if len(sys.argv) > 1 else "main.cpp"
    out = sys.argv[2] if len(sys.argv) > 2 else "JellyCalc.exe"
    # 只有正式入口（main.cpp）打成 GUI 程序：无控制台黑窗口 + 内嵌字体资源。
    # 其余 scratch 实验程序（如性能分析版）仍按控制台程序编译，方便看调试输出。
    gui = os.path.abspath(os.path.join(HERE, src)) == os.path.join(HERE, "main.cpp")
    env = msvc_env()
    obj_dir = os.path.join(HERE, "build")
    os.makedirs(obj_dir, exist_ok=True)

    # 直接使用 cl.exe 的绝对路径，避免某些受限环境不按 PATH 搜索可执行文件
    cl_exe = os.path.join(env.get("VCToolsInstallDir", ""), "bin", "Hostx64", "x64", "cl.exe")
    cmd = [
        cl_exe, "/nologo", "/std:c++17", "/utf-8", "/EHsc", "/O2", "/MT", "/W3", "/D_CRT_SECURE_NO_WARNINGS",
        "/Fo:" + obj_dir + "\\", "/Fe:" + os.path.join(HERE, out),
        os.path.join(HERE, src),
    ]
    if gui:
        # 1) 字体子集（只含界面用到的字符，约 300 KB）2) 编成资源 .res
        sys.path.insert(0, os.path.join(HERE, "tools"))
        import subset_font
        subset_font.ensure_subset()
        res_file = compile_resource("jellycalc.rc", os.path.join(obj_dir, "jellycalc.res"), env)
        cmd.append(res_file)
    cmd += ["user32.lib", "gdi32.lib", "ole32.lib", "windowscodecs.lib"]
    if gui:
        # GUI 子系统：双击不弹控制台窗口；入口仍是普通的 main()
        cmd += ["/link", "/SUBSYSTEM:WINDOWS", "/ENTRY:mainCRTStartup"]
    print("[build] 正在编译", src, "->", out)
    proc = subprocess.run(cmd, cwd=HERE, env=env)
    if proc.returncode != 0:
        raise SystemExit("编译失败，退出码 {}".format(proc.returncode))
    print("[build] 完成：{}".format(os.path.join(HERE, out)))


if __name__ == "__main__":
    main()
