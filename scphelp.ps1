param(
    [switch]$up,
    [switch]$down,
    [switch]$pullexe,
    [string]$exe = "~/woi/main.exe",
    [string]$conn = "user:password@your-server-ip:22/~/woi.zip"
)

# Parse username:password@host:port/zipfile
if ($conn -notmatch '^(?<user>[^:]+):(?<pass>[^@]+)@(?<host>[^:]+):(?<port>\d+)/(?<path>.+)$') {
    Write-Error "Invalid connection string. Expected: username:password@host:port/zipfile"
    exit 1
}

$User       = $Matches['user']
$Password   = $Matches['pass']
$HostAddr   = $Matches['host']
$Port       = $Matches['port']
$RemotePath = $Matches['path']
$ZipName    = Split-Path -Leaf $Matches['path']
$FolderName = [System.IO.Path]::GetFileNameWithoutExtension($ZipName)

function Invoke-ScpWithPassword {
    param([string[]]$ScpArgs)

    $helperPath = Join-Path $PWD "_woi_askpass.cmd"
    "@echo off`r`necho %WOI_SSH_PASS%" | Set-Content -Path $helperPath -Encoding ASCII

    $env:WOI_SSH_PASS        = $Password
    $env:SSH_ASKPASS         = $helperPath
    $env:SSH_ASKPASS_REQUIRE = "force"

    try {
        & scp.exe -P $Port -o StrictHostKeyChecking=accept-new @ScpArgs
        if ($LASTEXITCODE -ne 0) {
            throw "scp failed with exit code $LASTEXITCODE"
        }
    }
    finally {
        Remove-Item Env:WOI_SSH_PASS -ErrorAction SilentlyContinue
        Remove-Item Env:SSH_ASKPASS -ErrorAction SilentlyContinue
        Remove-Item Env:SSH_ASKPASS_REQUIRE -ErrorAction SilentlyContinue
        Remove-Item $helperPath -Force -ErrorAction SilentlyContinue
    }
}

if ($up) {
    $items = Get-ChildItem -Force | Where-Object {
        $_.FullName -ne $PSCommandPath -and $_.Name -notin @($ZipName, "_woi_askpass.cmd")
    }

    if ($items.Count -eq 0) {
        Write-Error "Nothing to zip in current directory."
        exit 1
    }

    $stageDir = Join-Path $env:TEMP $FolderName

    try {
        Remove-Item $stageDir -Recurse -Force -ErrorAction SilentlyContinue
        New-Item -ItemType Directory -Path $stageDir | Out-Null
        Copy-Item -Path $items.FullName -Destination $stageDir -Recurse

        Write-Host "Zipping current directory into $ZipName ($FolderName/)..."
        Compress-Archive -Path $stageDir -DestinationPath $ZipName -Force

        Write-Host "Uploading $ZipName to ${User}@${HostAddr}:${RemotePath} (port $Port)..."
        Invoke-ScpWithPassword -ScpArgs @($ZipName, "${User}@${HostAddr}:${RemotePath}")

        Write-Host "Upload complete."
    }
    finally {
        Remove-Item $stageDir -Recurse -Force -ErrorAction SilentlyContinue
        Remove-Item $ZipName -Force -ErrorAction SilentlyContinue
    }
}
elseif ($down) {
    $extractTmp = Join-Path $env:TEMP ("_extract_" + $FolderName)

    try {
        Write-Host "Downloading ${User}@${HostAddr}:${RemotePath} (port $Port)..."
        Invoke-ScpWithPassword -ScpArgs @("${User}@${HostAddr}:${RemotePath}", $ZipName)

        Write-Host "Extracting $ZipName and overwriting existing files..."
        Remove-Item $extractTmp -Recurse -Force -ErrorAction SilentlyContinue
        Expand-Archive -Path $ZipName -DestinationPath $extractTmp -Force

        $innerFolder = Join-Path $extractTmp $FolderName
        $sourceDir = if (Test-Path $innerFolder) { $innerFolder } else { $extractTmp }

        Get-ChildItem -Path $sourceDir -Force | Copy-Item -Destination "." -Recurse -Force

        Write-Host "Download & extract complete."
    }
    finally {
        Remove-Item $extractTmp -Recurse -Force -ErrorAction SilentlyContinue
        Remove-Item $ZipName -Force -ErrorAction SilentlyContinue
    }
}
elseif ($pullexe) {
    $exeName = Split-Path -Leaf $exe
    Write-Host "Pulling ${User}@${HostAddr}:${exe} -> .\$exeName (port $Port)..."
    Invoke-ScpWithPassword -ScpArgs @("${User}@${HostAddr}:${exe}", ".\$exeName")
    Write-Host "Pulled $exeName."
}
else {
    Write-Host "Usage: .\scphelp.ps1 -up [-conn user:pass@host:port/~/woi.zip]"
    Write-Host "       .\scphelp.ps1 -down [-conn user:pass@host:port/~/woi.zip]"
    Write-Host "       .\scphelp.ps1 -pullexe [-exe ~/woi/main.exe]"
}
