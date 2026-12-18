# SPDX-License-Identifier: Apache-2.0
[CmdletBinding()]
param(
    [ValidateSet('All', 'Firmware', 'Test', 'Integration', 'Usb', 'Can', 'Rs485', 'Storage')][string]$Mode = 'All',
    [string]$ZephyrBase = 'C:\Users\JINGJINGPENG\zephyr_workspace\zephyrproject\deps\zephyr',
    [string]$SdkRoot = 'C:\Users\JINGJINGPENG\zephyr-sdk-1.0.1',
    [string]$ToolsEnvironment = 'C:\Users\JINGJINGPENG\.zinstaller\env.ps1',
    [string]$QemuRuntimeDirectory = 'C:\Program Files\Git\ucrt64\bin'
)

$ErrorActionPreference = 'Stop'
$env:PYTHONDONTWRITEBYTECODE = '1'
$env:GIT_OPTIONAL_LOCKS = '0'
. $ToolsEnvironment
$env:ZEPHYR_BASE = $ZephyrBase
$env:ZEPHYR_SDK_INSTALL_DIR = $SdkRoot
$env:ZEPHYR_TOOLCHAIN_VARIANT = 'zephyr'
if (Test-Path -LiteralPath (Join-Path $QemuRuntimeDirectory 'libgcc_s_seh-1.dll')) {
    $env:PATH = "$QemuRuntimeDirectory;$env:PATH"
}
& python (Join-Path $PSScriptRoot 'build.py') --mode $Mode.ToLower() --zephyr-base $ZephyrBase --sdk $SdkRoot
exit $LASTEXITCODE
