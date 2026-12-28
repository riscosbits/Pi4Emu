# Build the Windows launcher and its local MCP/console client.
[CmdletBinding()]
param([string]$Output = "$PSScriptRoot\bin", [string]$Llvm = "")
$ErrorActionPreference="Stop"
$Output = [IO.Path]::GetFullPath($Output)
[void][IO.Directory]::CreateDirectory($Output)
$compiler=Join-Path $env:WINDIR "Microsoft.NET\Framework64\v4.0.30319\csc.exe"
$options=@('/nologo','/optimize+','/platform:x64','/codepage:65001','/warnaserror+','/r:System.Web.Extensions.dll',
    '/r:System.IO.Compression.dll','/r:System.Drawing.dll','/r:System.Windows.Forms.dll')
$module=Join-Path $Output 'PiControl.bin'
$icon=Join-Path $Output 'Pi4.ico'
Push-Location -LiteralPath $PSScriptRoot
try {
    if ($Llvm) {
        $obj=Join-Path $Output 'PiControl.o'
        & "$Llvm\clang.exe" --target=armv7a-none-eabi -c PiControl.s -o $obj
        if ($LASTEXITCODE) { throw 'PiControl assembly failed' }
        $symbols=& "$Llvm\llvm-readobj.exe" --relocations $obj
        if ($LASTEXITCODE -or $symbols -match 'R_ARM_') {throw 'Relocations remain in PiControl'}
        & "$Llvm\llvm-objcopy.exe" -O binary --only-section=.text $obj $module
        if ($LASTEXITCODE) {throw 'PiControl extraction failed'}
    } else {
        Copy-Item -LiteralPath 'PiControl,ffa' -Destination $module
    }
    if ((Get-FileHash -LiteralPath $module -Algorithm SHA256).Hash -ne 'DCC65D8ADFD2A725B4D706BAD6369AC523D3C84DABBE70855600B9A01D81BA0E') {
        throw 'Check PiControl against the reference module before embedding it'
    }
    & $compiler @options "/out:$Output\Mark.exe" Mark.cs
    if ($LASTEXITCODE) {throw 'Failed to compile icon generator'}
    & "$Output\Mark.exe" $icon
    if ($LASTEXITCODE) {throw 'Failed to generate the application icon'}
    $shared=@('Common.cs','Qmp.cs','Machine.cs','BaseCard.cs','Rom.cs','Share.cs','Input.cs','ArmDebug.cs','Execution.cs','Frames.cs','Bridge.cs')
    $usbTask=Join-Path $Output 'Pi4USB.bin'
    Copy-Item -LiteralPath 'Pi4USB,ff8' -Destination $usbTask
    & $compiler @options "/out:$Output\Pi4.exe" /target:winexe /main:Pi4.Window "/win32icon:$icon" /win32manifest:Pi4.manifest "/resource:$module,PiControl" "/resource:$usbTask,Pi4USB" @shared /r:System.Management.dll UsbDrives.cs Widgets.cs Shortcut.cs CardSetup.cs Window.cs
    if ($LASTEXITCODE) {throw 'Failed to compile the launcher'}
    & $compiler @options "/out:$Output\Pi4Control.exe" "/win32icon:$icon" "/resource:$module,PiControl" /main:Pi4.Client @shared Lab.cs Client.cs
    if ($LASTEXITCODE) {throw 'Failed to compile the bridge client'}
    Write-Host "Built Pi4.exe and Pi4Control.exe in $Output"
} finally { Pop-Location }
