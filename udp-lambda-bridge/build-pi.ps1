param(
    [string]$RemoteHost = "toadmail-hub",
    [string]$RemoteUser = "pi",
    [string]$RemotePassword = "pi",
    [string]$RemoteDir = "/home/pi/udp-lambda-bridge-pi"
)

# Plain SSH/SCP build (via the Posh-SSH module) — replaces
# udp-lambda-bridge-pi.vcxproj and VS's Linux remote build, which turned
# out too unreliable to keep debugging blind (flaky remote connection, an
# opaque generated link command line, no usable verbose output even once
# enabled). Every command here is visible and runs exactly as written — no
# IDE-generated command line to reverse-engineer.
#
# Password auth, defaulting to the well-known stock Raspberry Pi password —
# deliberately not hardened for now (toadmail-hub is a home-LAN-only
# device); override with -RemotePassword if that's ever changed.

if (-not (Get-Module -ListAvailable -Name Posh-SSH)) {
    Install-Module -Name Posh-SSH -Scope CurrentUser -Force
}
Import-Module Posh-SSH

$scriptDir = $PSScriptRoot

$sourceFiles = @(
    (Join-Path $scriptDir "main.c")
    (Join-Path $scriptDir "udp_io.c")
    (Join-Path $scriptDir "udp_io.h")
    (Join-Path $scriptDir "CommandCentreClient.c")
    (Join-Path $scriptDir "CommandCentreClient.h")
    (Join-Path $scriptDir "DesiredStateReader.c")
    (Join-Path $scriptDir "DesiredStateReader.h")
    (Join-Path $scriptDir "CMakeLists.txt")
)

$securePassword = ConvertTo-SecureString $RemotePassword -AsPlainText -Force
$credential = New-Object System.Management.Automation.PSCredential($RemoteUser, $securePassword)

Write-Host "Connecting to $RemoteHost ..." -ForegroundColor Cyan
$session = New-SSHSession -ComputerName $RemoteHost -Credential $credential -AcceptKey -ErrorAction Stop

try {
    Write-Host "Creating $RemoteDir ..." -ForegroundColor Cyan
    Invoke-SSHCommand -SSHSession $session -Command "mkdir -p $RemoteDir" | Out-Null

    Write-Host "Copying sources ..." -ForegroundColor Cyan
    foreach ($file in $sourceFiles) {
        Set-SCPItem -ComputerName $RemoteHost -Credential $credential -Path $file -Destination $RemoteDir -AcceptKey | Out-Null
    }

    Write-Host "Configuring and building ..." -ForegroundColor Cyan
    $result = Invoke-SSHCommand -SSHSession $session -Command "cd $RemoteDir && cmake -S . -B build && cmake --build build"
    Write-Host $result.Output
    if ($result.Error) {
        Write-Host $result.Error -ForegroundColor Yellow
    }

    if ($result.ExitStatus -ne 0) {
        Write-Host "Build failed" -ForegroundColor Red
        exit 1
    }

    Write-Host "Build succeeded: $RemoteDir/build/udp-lambda-bridge-pi" -ForegroundColor Green

    Write-Host "Installing systemd service ..." -ForegroundColor Cyan
    # ExecStart needs an absolute path, which depends on -RemoteDir - templated
    # here rather than hardcoded in the committed .service file so the two
    # can't drift apart.
    # Forced to LF - a stray CRLF in a systemd unit file (easy to pick up
    # editing on Windows) can leave an invisible trailing \r on a line like
    # ExecStart=, which then fails with a confusing "No such file or
    # directory" since the \r becomes part of the path.
    $serviceTemplate = (Get-Content (Join-Path $scriptDir "udp-lambda-bridge-pi.service") -Raw) -replace "`r`n", "`n"
    $servicePath = Join-Path $env:TEMP "udp-lambda-bridge-pi.service"
    $serviceTemplate.Replace("@REMOTE_DIR@", $RemoteDir) | Set-Content -Path $servicePath -NoNewline

    Set-SCPItem -ComputerName $RemoteHost -Credential $credential -Path $servicePath -Destination $RemoteDir -AcceptKey | Out-Null
    Remove-Item $servicePath

    # Requires passwordless sudo for $RemoteUser, which is the Raspberry Pi
    # OS default for the "pi" user - matches this script's already-relaxed
    # security posture (stock SSH password) for a home-LAN-only device.
    #
    # Installed enabled and (re)started, not disabled/stopped - a previous
    # version left it disabled and stopped after every build, on the theory
    # that a rebuild shouldn't clobber whatever's currently running. In
    # practice that silently re-disabled the service on every rebuild, which
    # went unnoticed until a power blip rebooted the Pi and the service
    # didn't come back (it had only ever been started by hand, never
    # enabled) - a month-long outage traced back to this. Always enabling
    # and starting means a rebuild can never leave the service in a state
    # that doesn't survive a reboot.
    $installCommand = "sudo cp $RemoteDir/udp-lambda-bridge-pi.service /etc/systemd/system/udp-lambda-bridge-pi.service " +
        "&& sudo systemctl daemon-reload " +
        "&& sudo systemctl enable --now udp-lambda-bridge-pi"
    $result = Invoke-SSHCommand -SSHSession $session -Command $installCommand
    Write-Host $result.Output
    if ($result.Error) {
        Write-Host $result.Error -ForegroundColor Yellow
    }

    if ($result.ExitStatus -ne 0) {
        Write-Host "Service install failed - is /etc/udp-lambda-bridge-pi.env set up? See README's 'Deploying as a service'." -ForegroundColor Red
        exit 1
    }

    Write-Host "Service installed, enabled and running" -ForegroundColor Green

    Write-Host "Installing persistent journald config ..." -ForegroundColor Cyan
    # Same LF-normalize-via-tempfile as the .service file above - a stray
    # CRLF picked up from a Windows checkout is just as capable of
    # confusing journald's parser as it was of breaking ExecStart=.
    $journaldConfContent = (Get-Content (Join-Path $scriptDir "50-persistent-journal.conf") -Raw) -replace "`r`n", "`n"
    $journaldConfPath = Join-Path $env:TEMP "50-persistent-journal.conf"
    $journaldConfContent | Set-Content -Path $journaldConfPath -NoNewline

    Set-SCPItem -ComputerName $RemoteHost -Credential $credential -Path $journaldConfPath -Destination $RemoteDir -AcceptKey | Out-Null
    Remove-Item $journaldConfPath

    # journald.conf.d/ drop-in rather than editing journald.conf directly -
    # reapplied idempotently on every build so it survives an SD card
    # re-image the same way the service's enabled state does above, instead
    # of being a one-time manual step that quietly stops being true.
    #
    # Filename has to sort *after* Raspberry Pi OS's own vendor drop-in
    # (/usr/lib/systemd/journald.conf.d/40-rpi-volatile-storage.conf, which
    # forces Storage=volatile to spare the SD card) - systemd merges every
    # journald.conf.d drop-in from both /etc and /usr/lib into one list
    # sorted by filename across both directories, and whichever sets a
    # given directive last wins, regardless of which directory it came
    # from. A "10-" prefix silently lost to the vendor's "40-" and kept
    # writing to volatile /run the whole time despite installing cleanly -
    # confirmed live on 2026-12-19 via `journalctl --header` still showing
    # /run/log/journal after this ran with no errors.
    # The restart alone isn't enough to take effect without a reboot -
    # systemd-journal-flush.service (which migrates the live journal from
    # volatile /run to persistent /var) only runs once per boot and doesn't
    # re-fire just because journald restarted with a new Storage= value.
    # Confirmed live on 2026-12-19: after the restart, `journalctl --header`
    # still showed /run/log/journal with zero errors anywhere, right up
    # until `journalctl --flush` was run by hand - this makes that step
    # part of every build instead of something to remember after the fact.
    $journaldInstallCommand = "sudo mkdir -p /etc/systemd/journald.conf.d " +
        "&& sudo cp $RemoteDir/50-persistent-journal.conf /etc/systemd/journald.conf.d/50-persistent-journal.conf " +
        "&& sudo systemctl restart systemd-journald " +
        "&& sudo journalctl --flush"
    $result = Invoke-SSHCommand -SSHSession $session -Command $journaldInstallCommand
    Write-Host $result.Output
    if ($result.Error) {
        Write-Host $result.Error -ForegroundColor Yellow
    }

    if ($result.ExitStatus -ne 0) {
        Write-Host "journald config install failed" -ForegroundColor Red
        exit 1
    }

    Write-Host "Persistent journald config installed" -ForegroundColor Green
}
finally {
    Remove-SSHSession -SSHSession $session | Out-Null
}
