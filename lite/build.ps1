param([switch]$EmbedKey)
$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $MyInvocation.MyCommand.Path
# Prefer $env:MINGW_ROOT, then C:\mingw64\bin, then g++ already on PATH.
$mingw = $env:MINGW_ROOT
if (-not $mingw -or -not (Test-Path (Join-Path $mingw 'g++.exe'))) { $mingw = 'C:\mingw64\bin' }
if (-not (Test-Path (Join-Path $mingw 'g++.exe'))) {
  $cmd = Get-Command g++ -ErrorAction SilentlyContinue
  if ($cmd) { $mingw = Split-Path -Parent $cmd.Source }
}
if (Test-Path (Join-Path $mingw 'g++.exe')) { $env:PATH = "$mingw;$env:PATH" }
if (-not (Test-Path (Join-Path $root 'icon.ico'))) { throw 'lite\icon.ico not found: icons are not shipped with this repository, provide your own ico file' }
$header = Join-Path $root 'builtin_key.h'
Push-Location $root
try {
  if ($EmbedKey) {
    $key = $env:DEEPSEEK_API_KEY
    if ([string]::IsNullOrWhiteSpace($key)) {
      $key = (Get-ItemProperty -Path 'HKCU:\Environment' -Name 'DEEPSEEK_API_KEY' -ErrorAction SilentlyContinue).DEEPSEEK_API_KEY
    }
    if ([string]::IsNullOrWhiteSpace($key)) {
      $sec = Read-Host 'Enter the DeepSeek API Key to embed (hidden input)' -AsSecureString
      $bstr = [Runtime.InteropServices.Marshal]::SecureStringToBSTR($sec)
      try { $key = [Runtime.InteropServices.Marshal]::PtrToStringBSTR($bstr) }
      finally { [Runtime.InteropServices.Marshal]::ZeroFreeBSTR($bstr) }
    }
    $key = "$key".Trim()
    if ([string]::IsNullOrWhiteSpace($key)) { throw 'No API key was provided' }
    if ($key -notmatch '^sk-[A-Za-z0-9_\-]{20,}$') { throw 'API key format looks wrong (expected sk-...)' }
    if ($key -match '["\\\r\n]') { throw 'DEEPSEEK_API_KEY contains unexpected characters' }
    $content = "#pragma once`r`n#define MEMO_BUILTIN_KEY L`"$key`"`r`n"
    Set-Content -Path $header -Value $content -Encoding ASCII -NoNewline
  }
  & windres -I . memo.rc -O coff -o memo_res.o
  if ($LASTEXITCODE -ne 0) { throw "windres failed" }
  & g++ -std=c++17 -O2 -s -static -mwindows -municode -finput-charset=UTF-8 -fexec-charset=UTF-8 -D_WIN32_WINNT=0x0601 -DNOMINMAX -DUNICODE -D_UNICODE -c memo.cpp -o memo.o
  if ($LASTEXITCODE -ne 0) { throw "compile failed" }
  & g++ -s -static -mwindows -municode memo.o memo_res.o -o memo.exe -lcomctl32 -limm32 -luser32 -lgdi32 -ladvapi32 -lshell32 -lole32 -lwinhttp -lgdiplus
  if ($LASTEXITCODE -ne 0) { throw "link failed" }
  New-Item -ItemType Directory -Force -Path (Join-Path (Split-Path -Parent $root) 'dist') | Out-Null
  $outName = if ($EmbedKey) { 'hidesuwa-chat-special.exe' } else { 'hidesuwa-chat.exe' }
  $dstExe = Join-Path (Split-Path -Parent $root) "dist\$outName"
  $procName = $outName -replace '\.exe$', ''
  Get-Process -Name $procName -ErrorAction SilentlyContinue | ForEach-Object {
    Write-Host "Stopping running $procName (PID $($_.Id))..."
    Stop-Process -Id $_.Id -Force -ErrorAction SilentlyContinue
  }
  Start-Sleep -Milliseconds 400
  Copy-Item memo.exe $dstExe -Force
  # Special builds must use the newly embedded key: drop any old key stream on the exe.
  Remove-Item -Path $dstExe -Stream 'api_key.txt' -ErrorAction SilentlyContinue
  if (-not $EmbedKey) { Remove-Item -Path $dstExe -Stream 'api_key.txt' -ErrorAction SilentlyContinue }
  Get-Item (Join-Path (Split-Path -Parent $root) "dist\$outName") | Select-Object FullName, Length, LastWriteTime
} finally {
  if ($EmbedKey -and (Test-Path $header)) { Remove-Item $header -Force }
  Pop-Location
}
