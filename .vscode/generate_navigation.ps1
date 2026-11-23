<#
.SYNOPSIS
    一键生成/修复 STM32 VS Code 代码跳转与智能提示配置 (PowerShell 入口)
.DESCRIPTION
    调用 generate_navigation.py 解析 Keil uvprojx 并生成 compile_commands.json 与 .clangd
.PARAMETER DryRun
    仅预览生成内容，不实际修改磁盘
.PARAMETER Restore
    从 .bak 备份恢复原有配置并移除生成的文件
#>

param(
    [switch]$DryRun,
    [switch]$Restore
)

$ScriptDir = Split-Path -Parent $MyInvocation.MyCommand.Path
$PythonScript = Join-Path $ScriptDir "generate_navigation.py"

$ArgsList = @()
if ($DryRun) {
    $ArgsList += "--dry-run"
}
if ($Restore) {
    $ArgsList += "--restore"
}

python $PythonScript @ArgsList
