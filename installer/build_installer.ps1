
# Builds release\NapWall-Setup.exe from bin\64\NapWall.exe
# Both the app and the installer are signed with the NAPLEON code signing certificate
# (Cert:\CurrentUser\My, subject "CN=NAPLEON, O=NAPLEON") when it is present.
$ErrorActionPreference = 'Stop'
$here = Split-Path -Parent $MyInvocation.MyCommand.Path
$root = Split-Path -Parent $here
$vc = "C:\Program Files\Microsoft Visual Studio\18\Community\VC\Auxiliary\Build\vcvars64.bat"

function Get-SignTool {
	$kits = 'C:\Program Files (x86)\Windows Kits\10\bin'
	Get-ChildItem $kits -Recurse -Filter signtool.exe -ErrorAction SilentlyContinue |
		Where-Object { $_.FullName -match '\\x64\\' } |
		Sort-Object FullName -Descending |
		Select-Object -First 1 -ExpandProperty FullName
}

function Invoke-Sign([string]$file) {
	$cert = Get-ChildItem Cert:\CurrentUser\My -CodeSigningCert |
		Where-Object { $_.Subject -eq 'CN=NAPLEON, O=NAPLEON' -and $_.NotAfter -gt (Get-Date) } |
		Sort-Object NotAfter -Descending | Select-Object -First 1

	if (-not $cert) { Write-Warning "No NAPLEON signing certificate, $file stays unsigned"; return }

	$signtool = Get-SignTool
	if (-not $signtool) { Write-Warning "signtool.exe not found, $file stays unsigned"; return }

	# timestamp keeps the signature valid after the certificate expires; skip it when offline
	& $signtool sign /q /fd SHA256 /sha1 $cert.Thumbprint /d "NapWall" /tr http://timestamp.digicert.com /td SHA256 $file
	if ($LASTEXITCODE -ne 0) {
		Write-Warning "Timestamp server unreachable, signing without a timestamp"
		& $signtool sign /q /fd SHA256 /sha1 $cert.Thumbprint /d "NapWall" $file
		if ($LASTEXITCODE -ne 0) { throw "signing failed: $file" }
	}
}

New-Item -ItemType Directory -Force "$here\payload", "$here\obj", "$root\release" | Out-Null

Invoke-Sign "$root\bin\64\NapWall.exe"
Copy-Item "$root\bin\64\NapWall.exe" "$here\payload\NapWall.exe" -Force

$cmd = "`"$vc`" >nul 2>nul && cd /d `"$here`" && rc /nologo /fo obj\setup.res setup.rc && cl /nologo /O2 /W3 /WX /DUNICODE /D_UNICODE /Foobj\ setup.c obj\setup.res /Fe:`"$root\release\NapWall-Setup.exe`" /link /SUBSYSTEM:WINDOWS /MANIFEST:NO user32.lib gdi32.lib shell32.lib ole32.lib advapi32.lib dwmapi.lib"
cmd /c $cmd
if ($LASTEXITCODE -ne 0) { throw "installer build failed" }

Invoke-Sign "$root\release\NapWall-Setup.exe"

Get-Item "$root\release\NapWall-Setup.exe"
