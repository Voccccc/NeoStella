param(
    [string]$Rom,
    [string]$Output = (Join-Path (Split-Path $PSScriptRoot -Parent) 'neostella-native.exe'),
    [string]$Clang,
    [string]$Python
)

$ErrorActionPreference = 'Stop'
$source = Split-Path $PSScriptRoot -Parent
$cache = Join-Path ([Environment]::GetFolderPath('LocalApplicationData')) 'NeoStella/native-tools'
$work = $null

function Get-Sha256($Path) {
    $sha = [Security.Cryptography.SHA256]::Create()
    $stream = [IO.File]::OpenRead($Path)
    try {
        return [BitConverter]::ToString($sha.ComputeHash($stream)).Replace('-', '')
    } finally {
        $stream.Dispose()
        $sha.Dispose()
    }
}

function Install-Tool($Name, $Url, $Hash, $RelativeExe) {
    $cached = Join-Path $cache $Name
    $exe = Join-Path $cached $RelativeExe
    if (Test-Path -LiteralPath $exe -PathType Leaf) { return $exe }

    Write-Host "Downloading $Name..."
    $archive = Join-Path $work ([IO.Path]::GetFileName($Url))
    & "$env:SystemRoot\System32\curl.exe" -fsSL --retry 2 -o $archive $Url
    if ($LASTEXITCODE -ne 0) { throw "Could not download $Name." }
    if ((Get-Sha256 $archive) -ne $Hash) {
        throw "Checksum verification failed for $Name."
    }
    $expanded = Join-Path $work $Name
    New-Item -ItemType Directory -Path $expanded | Out-Null
    & "$env:SystemRoot\System32\tar.exe" -xf $archive -C $expanded
    if ($LASTEXITCODE -ne 0 -or !(Test-Path -LiteralPath (Join-Path $expanded $RelativeExe))) {
        throw "Could not extract $Name."
    }
    try {
        [IO.Directory]::Move($expanded, $cached)
    } catch {
        if (!(Test-Path -LiteralPath $exe -PathType Leaf)) { throw }
    }
    return $exe
}

try {
    if (!$Rom) {
        Add-Type -AssemblyName System.Windows.Forms
        $picker = New-Object System.Windows.Forms.OpenFileDialog
        try {
            $picker.Title = 'Select your Atari Video Chess ROM'
            $picker.Filter = 'Atari cartridge ROM (*.bin;*.a26)|*.bin;*.a26|All files (*.*)|*.*'
            if ($picker.ShowDialog() -ne [Windows.Forms.DialogResult]::OK) { exit 0 }
            $Rom = $picker.FileName
        } finally {
            $picker.Dispose()
        }
    }

    $Rom = (Resolve-Path -LiteralPath $Rom).ProviderPath
    $expected = 'd44f2a115393b0a6cbcd5398d62369e652f3670a9ee585883d183e740edad0f7'
    if ((Get-Sha256 $Rom) -ne $expected) {
        throw 'This file is not the supported 4 KiB Atari Video Chess ROM.'
    }
    $cache = [IO.Path]::GetFullPath($cache)
    New-Item -ItemType Directory -Force -Path $cache | Out-Null
    $work = Join-Path $cache ([Guid]::NewGuid().ToString('N'))
    New-Item -ItemType Directory -Path $work | Out-Null

    if (!$Clang) {
        $Clang = Install-Tool 'llvm-mingw-20260616' `
            'https://github.com/mstorsjo/llvm-mingw/releases/download/20260616/llvm-mingw-20260616-ucrt-x86_64.zip' `
            'b9b68a4d276e16fa25802aaba458e4638f64b3884c290aaccdc2d87083b6ca35' `
            'llvm-mingw-20260616-ucrt-x86_64/bin/clang++.exe'
    }
    if (!$Python) {
        $Python = Install-Tool 'python-3.12.13-20260807' `
            'https://github.com/astral-sh/python-build-standalone/releases/download/20260807/cpython-3.12.13%2B20260807-x86_64-pc-windows-msvc-install_only_stripped.tar.gz' `
            '18bcc65b17921806b72cdc88bcf000bf67a2c99a8fc381fe1629f2b9ba56858d' `
            'python/python.exe'
    }

    Write-Host 'Translating the cartridge locally...'
    & $Python (Join-Path $PSScriptRoot 'translate.py') $Rom --native (Join-Path $work 'native.generated.inc')
    if ($LASTEXITCODE -ne 0) { throw 'ROM translation failed.' }
    $assets = Join-Path $source 'assets'
    $resource = Join-Path $work 'neostella.res'
    $resourceCompiler = Join-Path (Split-Path $Clang -Parent) 'llvm-rc.exe'
    & $resourceCompiler /I $assets /FO $resource (Join-Path $assets 'neostella.rc')
    if ($LASTEXITCODE -ne 0) { throw 'Windows icon compilation failed.' }

    $built = Join-Path $work 'neostella-native.exe'
    & $Clang -std=c++17 -O3 -static -pthread -DNEOSTELLA_NATIVE=1 -DNEOSTELLA_DEFAULT_NATIVE=1 -I $work `
        (Join-Path $source 'src/main.cpp') (Join-Path $source 'src/machine.cpp') `
        (Join-Path $source 'src/chess.cpp') $resource -o $built
    if ($LASTEXITCODE -ne 0 -or !(Test-Path -LiteralPath $built -PathType Leaf)) {
        throw 'Native compilation failed.'
    }
    $Output = [IO.Path]::GetFullPath($Output)
    if ($Output -eq $Rom) { throw 'Choose an executable output path distinct from the ROM.' }
    Copy-Item -LiteralPath $built -Destination $Output -Force
    Write-Host "Created $Output"
    Write-Host 'Native is the default backend. In your UCI GUI, set ROM to the path of your ROM.'
    Write-Host 'Keep the generated executable on your machine. It contains translated cartridge code.'
} catch {
    [Console]::Error.WriteLine($_.Exception.Message)
    exit 1
} finally {
    if ($work -and [IO.Path]::GetDirectoryName([IO.Path]::GetFullPath($work)) -eq $cache -and
        (Test-Path -LiteralPath $work -PathType Container)) {
        Remove-Item -LiteralPath $work -Recurse -Force -ErrorAction SilentlyContinue
    }
}
