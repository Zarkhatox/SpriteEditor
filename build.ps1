param(
    [string]$CompilerBin = 'C:\msys64\ucrt64\bin',
    [string]$OutputPath = 'SpriteEditor.exe'
)

$ErrorActionPreference = 'Stop'
Push-Location -LiteralPath $PSScriptRoot
$resource = Join-Path ([System.IO.Path]::GetTempPath()) ('SpriteEditor-' + [guid]::NewGuid() + '.o')
$previousPath = $env:Path
try {
    $compiler = Join-Path $CompilerBin 'g++.exe'
    $windres = Join-Path $CompilerBin 'windres.exe'
    if (!(Test-Path -LiteralPath $compiler) -or !(Test-Path -LiteralPath $windres)) {
        throw "g++.exe ou windres.exe introuvable dans $CompilerBin. Passez le dossier bin de MinGW-w64 avec -CompilerBin."
    }
    $env:Path = "$(Resolve-Path -LiteralPath $CompilerBin);$previousPath"

    & $windres --codepage=65001 app.rc -O coff -o $resource
    if ($LASTEXITCODE -ne 0) { throw 'Echec de la compilation des ressources.' }

    & $compiler -std=c++20 -O2 -Wall -Wextra -Wpedantic -DUNICODE -D_UNICODE -DNOMINMAX `
        -municode -mwindows -static -s main.cpp sprite.cpp png.cpp animation.cpp file_ops.cpp color_picker.cpp outline_dialog.cpp icons.cpp appearance.cpp $resource -o $OutputPath `
        -lgdi32 -lmsimg32 -ldwmapi -lole32 -luuid -lshell32 -lshlwapi -lwindowscodecs -ladvapi32 -lcomctl32
    if ($LASTEXITCODE -ne 0) { throw 'Echec de la compilation C++.' }

    Get-Item -LiteralPath $OutputPath
}
finally {
    $env:Path = $previousPath
    if (Test-Path -LiteralPath $resource) { Remove-Item -LiteralPath $resource }
    Pop-Location
}
