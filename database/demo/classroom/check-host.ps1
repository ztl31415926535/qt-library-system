# Read-only preflight. Run on the host, then on the reader PC with -Server <host IPv4>.
[CmdletBinding()]
param(
    [string]$Server = '127.0.0.1',
    [ValidateRange(1,65535)][int]$Port = 3306
)
$ErrorActionPreference = 'Stop'
$localCheck = $Server -eq '127.0.0.1'
if ($localCheck) {
    $addresses = Get-NetIPConfiguration | Where-Object { $_.IPv4DefaultGateway } |
        ForEach-Object { $_.IPv4Address.IPAddress }
    Write-Output ("Host IPv4 candidates: " + ($addresses -join ', '))
    $services = Get-Service -Name '*mysql*' -ErrorAction SilentlyContinue
    if (!$services) { Write-Output 'No Windows service named MySQL found. Check manually if using a custom service.' }
    foreach ($service in $services) { Write-Output ("{0}: {1}" -f $service.Name, $service.Status) }
}
$drivers = @(Get-OdbcDriver -Platform '64-bit' | Where-Object { $_.Name -like '*MySQL*Unicode*' })
Write-Output ("64-bit MySQL Unicode ODBC drivers: " + $drivers.Count)
$configExists = $env:QT_LIBRARY_CONFIG -and (Test-Path -LiteralPath $env:QT_LIBRARY_CONFIG -PathType Leaf)
Write-Output ("QT_LIBRARY_CONFIG file found: " + [bool]$configExists)
$client = New-Object System.Net.Sockets.TcpClient
try {
    $connect = $client.ConnectAsync($Server, $Port)
    $reachable = $connect.Wait(3000) -and $client.Connected
} catch {
    $reachable = $false
} finally {
    $client.Dispose()
}
Write-Output ("TCP {0}:{1} reachable: {2}" -f $Server, $Port, $reachable)
if (!$reachable -or !$drivers.Count -or !$configExists) {
    Write-Output 'Setup incomplete. Check host, port, driver and configuration before testing in Libra.'
    exit 1
}
Write-Output 'Preflight only. Verify shared mode, sign-in and cross-PC refresh in Libra.'
