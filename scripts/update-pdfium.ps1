param(
    [string]$Version = "latest"
)

$ErrorActionPreference = "Stop"
$RepoRoot = Split-Path -Parent $PSScriptRoot
$VendorDir = Join-Path $RepoRoot "vendor\pdfium"
$TempDir = Join-Path $env:TEMP ("sss-pdfium-" + [Guid]::NewGuid().ToString("N"))

try {
    New-Item -ItemType Directory -Force -Path $TempDir | Out-Null
    New-Item -ItemType Directory -Force -Path $VendorDir | Out-Null

    if ($Version -eq "latest") {
        $Url = "https://github.com/bblanchon/pdfium-binaries/releases/latest/download/pdfium-win-x64.tgz"
    } else {
        $Url = "https://github.com/bblanchon/pdfium-binaries/releases/download/$Version/pdfium-win-x64.tgz"
    }

    $Archive = Join-Path $TempDir "pdfium-win-x64.tgz"
    Write-Host "[sss] Downloading PDFium (BSD-3-Clause) from $Url ..."
    [Net.ServicePointManager]::SecurityProtocol = [Net.SecurityProtocolType]::Tls12
    Invoke-WebRequest -Uri $Url -OutFile $Archive -UseBasicParsing

    $ExtractDir = Join-Path $TempDir "extract"
    New-Item -ItemType Directory -Force -Path $ExtractDir | Out-Null
    & tar -xzf $Archive -C $ExtractDir
    if ($LASTEXITCODE -ne 0) { throw "tar extraction failed with exit code $LASTEXITCODE" }

    foreach ($sub in @("bin", "include")) {
        $src = Join-Path $ExtractDir $sub
        $dst = Join-Path $VendorDir $sub
        if (Test-Path $src) {
            if (Test-Path $dst) { Remove-Item -Recurse -Force $dst }
            Copy-Item -Path $src -Destination $dst -Recurse
        }
    }
    foreach ($file in @("LICENSE", "VERSION")) {
        $srcFile = Join-Path $ExtractDir $file
        if (Test-Path $srcFile) {
            Copy-Item -Path $srcFile -Destination (Join-Path $VendorDir $file) -Force
        }
    }
    $DllPath = Join-Path $VendorDir "bin\pdfium.dll"
    if (Test-Path $DllPath) {
        $SzMb = [math]::Round((Get-Item $DllPath).Length / 1MB, 2)
        Write-Host "[sss] PDFium staged successfully at $DllPath ($SzMb MB)."
    } else {
        throw "pdfium.dll not found after extraction!"
    }
} finally {
    if (Test-Path $TempDir) { Remove-Item -Recurse -Force $TempDir -ErrorAction SilentlyContinue }
}
