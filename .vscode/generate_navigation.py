#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""
STM32F103C8T6_Template VS Code 代码导航与智能提示生成/修复脚本
该脚本解析 Keil MDK (.uvprojx) 工程元数据，为 VS Code 生成 compile_commands.json、
.clangd 配置以及 c_cpp_properties.json，以支持精准的代码跳转（F12 / Ctrl+Click）。
"""

from __future__ import annotations

import argparse
import json
import os
from pathlib import Path
import shutil
import sys
import xml.etree.ElementTree as ET


def backup_file(file_path: Path, dry_run: bool = False) -> None:
    """若文件存在且未创建备份，则将其备份为 .bak"""
    if not file_path.exists():
        return
    bak_path = file_path.with_suffix(file_path.suffix + ".bak")
    if not bak_path.exists():
        print(f"[备份] {file_path.name} -> {bak_path.name}")
        if not dry_run:
            shutil.copy2(file_path, bak_path)


def restore_backup(file_path: Path, dry_run: bool = False) -> None:
    """如果存在 .bak 备份，则恢复原有文件"""
    bak_path = file_path.with_suffix(file_path.suffix + ".bak")
    if bak_path.exists():
        print(f"[恢复] {bak_path.name} -> {file_path.name}")
        if not dry_run:
            shutil.copy2(bak_path, file_path)
            bak_path.unlink()
    elif file_path.exists():
        print(f"[清理新生成文件] {file_path.name}")
        if not dry_run:
            file_path.unlink()


def find_keil_include() -> Path | None:
    """探测系统中的 Keil ARMCLANG include 目录"""
    candidates = [
        Path(r"D:\Keil_v5\ARM\ARMCLANG\include"),
        Path(r"C:\Keil_v5\ARM\ARMCLANG\include"),
        Path(r"D:\Keil\ARM\ARMCLANG\include"),
        Path(r"C:\Keil\ARM\ARMCLANG\include"),
    ]
    for p in candidates:
        if p.exists() and (p / "arm_compat.h").exists():
            return p
    return None


def parse_uvprojx(uvprojx_path: Path, root_dir: Path) -> tuple[list[str], list[str], list[Path]]:
    """解析 MDK-ARM 工程文件中的宏定义、包含路径和源文件列表"""
    tree = ET.parse(uvprojx_path)
    proj_root = tree.getroot()
    target = proj_root.find(".//Target")
    if target is None:
        raise ValueError(f"未在 {uvprojx_path} 中找到有效的 Target 节点")

    proj_dir = uvprojx_path.parent

    # 1. 提取宏定义
    defines_str = target.find(".//Cads/VariousControls/Define").text or ""
    defines = [f"-D{d.strip()}" for d in defines_str.split(',') if d.strip()]

    # 2. 提取 Include 路径
    includes_str = target.find(".//Cads/VariousControls/IncludePath").text or ""
    include_paths = []
    for inc in includes_str.split(';'):
        inc = inc.strip()
        if not inc:
            continue
        p = (proj_dir / inc).resolve()
        if p.exists():
            include_paths.append(p.as_posix())

    # 3. 提取源文件（FileType == "1" 为 C 源码，FileType == "8" 为 C++ 源码）
    source_files = []
    for grp in target.findall(".//Group"):
        for f in grp.findall(".//File"):
            ft = f.find("FileType").text
            fp = f.find("FilePath").text
            if ft in ("1", "8"):
                full_p = (proj_dir / fp).resolve()
                if full_p.exists():
                    source_files.append(full_p)

    return defines, include_paths, source_files


def generate_configuration(root_dir: Path, uvprojx_path: Path, dry_run: bool = False) -> None:
    vscode_dir = root_dir / ".vscode"
    compile_commands_path = root_dir / "compile_commands.json"
    clangd_config_path = root_dir / ".clangd"
    c_cpp_prop_path = vscode_dir / "c_cpp_properties.json"
    settings_path = vscode_dir / "settings.json"

    print(f"[项目根目录] {root_dir}")
    print(f"[Keil 工程文件] {uvprojx_path}")

    # 解析工程文件
    proj_defines, proj_includes, source_files = parse_uvprojx(uvprojx_path, root_dir)

    # 探测 Keil ARMCLANG include（用于 arm_compat.h 等嵌入式编译器扩展）
    keil_inc = find_keil_include()
    extra_includes = []
    if keil_inc:
        extra_includes.append(f"-I{keil_inc.as_posix()}")
        print(f"[检测到 Keil 兼容头文件] {keil_inc}")

    # 汇总宏定义（确保 CMSIS 和 FreeRTOS 兼容 clangd / gcc 前端解析）
    compatibility_defines = [
        "-D__ARMCC_VERSION=6010050",
        "-D__forceinline=__attribute__((always_inline))",
        "-DF_CPU=72000000L",
    ]
    all_defines = proj_defines + [d for d in compatibility_defines if d not in proj_defines]
    all_includes = extra_includes + [f"-I{inc}" for inc in proj_includes]

    # 构建统一编译参数
    common_args = [
        "arm-none-eabi-gcc",
        "-c",
        "-mcpu=cortex-m3",
        "-mthumb",
    ] + all_defines + all_includes

    # 生成 compile_commands.json
    db_entries = []
    for src in source_files:
        cmd_args = common_args + [src.as_posix()]
        db_entries.append({
            "directory": root_dir.as_posix(),
            "command": " ".join(f'"{arg}"' if " " in arg else arg for arg in cmd_args),
            "file": src.as_posix(),
        })

    print(f"[统计] 发现 {len(source_files)} 个源文件，{len(all_includes)} 个包含目录")

    # 备份现有文件
    backup_file(compile_commands_path, dry_run)
    backup_file(clangd_config_path, dry_run)
    backup_file(c_cpp_prop_path, dry_run)
    backup_file(settings_path, dry_run)

    if dry_run:
        print("[预览模式] 未对磁盘做任何写入变更。")
        return

    vscode_dir.mkdir(parents=True, exist_ok=True)

    # 1. 写入 compile_commands.json
    compile_commands_path.write_text(
        json.dumps(db_entries, indent=2, ensure_ascii=False),
        encoding="utf-8"
    )
    print(f"[写入成功] {compile_commands_path.name} ({len(db_entries)} 个编译单元)")

    # 2. 写入 .clangd 配置
    clangd_content = (
        "# 本地 clangd 项目配置（由 generate_navigation.py 自动生成）\n"
        "CompileFlags:\n"
        "  Add:\n"
        "    - -Wno-unknown-attributes\n"
        "    - -Wno-unused-parameter\n"
        "    - -Wno-missing-declarations\n"
        "Diagnostics:\n"
        "  Suppress:\n"
        "    - unused-includes\n"
    )
    clangd_config_path.write_text(clangd_content, encoding="utf-8")
    print(f"[写入成功] {clangd_config_path.name}")

    # 3. 写入 .vscode/c_cpp_properties.json（兼容 Microsoft C/C++ 插件）
    cpp_prop_data = {
        "configurations": [
            {
                "name": "STM32F103",
                "compileCommands": "${workspaceFolder}/compile_commands.json",
                "intelliSenseMode": "gcc-arm",
                "cStandard": "c99"
            }
        ],
        "version": 4
    }
    c_cpp_prop_path.write_text(
        json.dumps(cpp_prop_data, indent=4, ensure_ascii=False),
        encoding="utf-8"
    )
    print(f"[写入成功] .vscode/{c_cpp_prop_path.name}")

    # 4. 清理并更新 .vscode/settings.json
    settings_data = {}
    if settings_path.exists():
        try:
            settings_data = json.loads(settings_path.read_text(encoding="utf-8"))
        except Exception:
            settings_data = {}
    # 清理历史残留的无效 cmake.sourceDirectory
    if "cmake.sourceDirectory" in settings_data:
        del settings_data["cmake.sourceDirectory"]
        print("[清理] 已移除残留的无效 cmake.sourceDirectory 配置")

    settings_path.write_text(
        json.dumps(settings_data, indent=4, ensure_ascii=False),
        encoding="utf-8"
    )
    print(f"[更新成功] .vscode/{settings_path.name}")


def main():
    parser = argparse.ArgumentParser(description="生成与修复嵌入式 VS Code 导航配置")
    parser.add_argument("--root", type=str, default=None, help="项目根目录路径")
    parser.add_argument("--uvprojx", type=str, default=None, help="Keil uvprojx 工程文件路径")
    parser.add_argument("--dry-run", action="store_true", help="预览生成结果，不实际写入磁盘")
    parser.add_argument("--restore", action="store_true", help="从 .bak 备份中恢复原文件并移除生成文件")

    args = parser.parse_args()

    # 自动推导根目录：若未指定，则根据本脚本所在路径推导
    if args.root:
        root_dir = Path(args.root).resolve()
    else:
        # 脚本若放在 <root>/.vscode/ 或 <root>/scripts/
        script_dir = Path(__file__).resolve().parent
        if script_dir.name in (".vscode", "scripts"):
            root_dir = script_dir.parent
        else:
            root_dir = script_dir

    if args.restore:
        print("[执行恢复操作] 正在从备份恢复配置...")
        restore_backup(root_dir / "compile_commands.json", args.dry_run)
        restore_backup(root_dir / ".clangd", args.dry_run)
        restore_backup(root_dir / ".vscode" / "c_cpp_properties.json", args.dry_run)
        restore_backup(root_dir / ".vscode" / "settings.json", args.dry_run)
        print("[完成] 备份已恢复。")
        return

    # 定位 uvprojx
    if args.uvprojx:
        uvprojx_path = Path(args.uvprojx).resolve()
    else:
        default_candidate = root_dir / "Projects" / "MDK-ARM" / "stm32f103.uvprojx"
        if default_candidate.exists():
            uvprojx_path = default_candidate
        else:
            found = list(root_dir.glob("Projects/**/*.uvprojx"))
            if not found:
                found = list(root_dir.glob("**/*.uvprojx"))
            if not found:
                print(f"[错误] 在 {root_dir} 下未找到任何 .uvprojx 工程文件", file=sys.stderr)
                sys.exit(1)
            uvprojx_path = found[0]

    generate_configuration(root_dir, uvprojx_path, args.dry_run)


if __name__ == "__main__":
    main()
