
# Makes this PC trust the NAPLEON code signing certificate, so NapWall shows
# "Verified publisher: NAPLEON" instead of "Unknown publisher".
# Only affects this computer. Run again with -Remove to undo.
param([switch]$Remove)

$cer = Join-Path (Split-Path -Parent $MyInvocation.MyCommand.Path) 'NAPLEON-CodeSigning.cer'

$isAdmin = ([Security.Principal.WindowsPrincipal][Security.Principal.WindowsIdentity]::GetCurrent()).IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)

if (-not $isAdmin) {
	$argList = @('-NoProfile', '-ExecutionPolicy', 'Bypass', '-File', "`"$($MyInvocation.MyCommand.Path)`"")
	if ($Remove) { $argList += '-Remove' }
	Start-Process powershell.exe -Verb RunAs -ArgumentList $argList -Wait
	exit
}

$cert = New-Object System.Security.Cryptography.X509Certificates.X509Certificate2 $cer

foreach ($store in 'Root', 'TrustedPublisher') {
	$s = New-Object System.Security.Cryptography.X509Certificates.X509Store $store, 'LocalMachine'
	$s.Open('ReadWrite')

	if ($Remove) { $s.Remove($cert) } else { $s.Add($cert) }

	$s.Close()
}

if ($Remove) {
	Write-Host "NAPLEON certificate removed from this PC." -ForegroundColor Yellow
} else {
	Write-Host "This PC now trusts NAPLEON ($($cert.Thumbprint))." -ForegroundColor Green
}

Start-Sleep -Seconds 3
