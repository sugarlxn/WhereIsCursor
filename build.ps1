param([switch]$Test)
$ErrorActionPreference = 'Stop'
Push-Location $PSScriptRoot
try {
    $compilerBin = Split-Path (Get-Command g++ -ErrorAction Stop).Source
    $originalPath = $env:Path
    $env:Path = "$compilerBin;$originalPath"
    $common = @('-std=c++17','-O2','-DNDEBUG','-DNOMINMAX','-D_WIN32_WINNT=0x0A00','-DWINVER=0x0A00','-DUNICODE','-D_UNICODE','-Wall','-Wextra','-Werror','-static','-static-libgcc','-static-libstdc++')
    & windres app.rc -O coff -o app.res
    if ($LASTEXITCODE) { throw 'Resource compilation failed' }
    & g++ @common -municode -mwindows -s main.cpp app.res -o PointerLiftNative.exe -lcomdlg32 -lshell32 -ladvapi32 -lgdiplus -lgdi32 -luser32
    if ($LASTEXITCODE) { throw 'Native build failed' }
    if ($Test) {
        & g++ @common tests.cpp app.res -o native-tests.exe -ladvapi32 -lgdiplus -lgdi32 -luser32
        if ($LASTEXITCODE) { throw 'Test build failed' }
        & .\native-tests.exe
        if ($LASTEXITCODE) { throw 'Native tests failed' }
    }
} finally { if ($originalPath) { $env:Path = $originalPath }; Pop-Location }
