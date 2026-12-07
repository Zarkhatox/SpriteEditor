param(
    [string]$CompilerBin = 'C:\msys64\ucrt64\bin',
    [string]$IsccPath = "${env:ProgramFiles}\Inno Setup 7\ISCC.exe"
)

$ErrorActionPreference = 'Stop'
Push-Location -LiteralPath $PSScriptRoot
try {
    if (!(Test-Path -LiteralPath $IsccPath)) { throw "Compilateur Inno Setup introuvable : $IsccPath. Précisez -IsccPath." }
    New-Item -ItemType Directory -Force -Path 'dist' | Out-Null
    & .\build.ps1 -CompilerBin $CompilerBin -OutputPath 'dist\SpriteEditor.exe'
    & $IsccPath 'installer.iss'
    if ($LASTEXITCODE -ne 0) { throw 'Echec de la creation de l installateur.' }
    Compress-Archive -LiteralPath 'dist\SpriteEditor.exe', 'README.md', 'CHANGELOG.md', 'icons-license.txt' `
        -DestinationPath 'dist\SpriteEditor-v0.1.1-alpha-portable-win64.zip' -Force
}
finally { Pop-Location }
