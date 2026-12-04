[CmdletBinding()]
param(
    [ValidateSet('cpu', 'hybrid')]
    [string]$Backend = 'cpu',
    [string]$OptimizerBuild = 'build/transfer-x64',
    [string]$ViewerBuild = 'build/mission-viewer',
    [string]$CudaWorker,
    [switch]$NoLaunch
)

$ErrorActionPreference = 'Stop'
$repo = Split-Path -Parent $PSScriptRoot

function Get-RepoPath([string]$Path) {
    if ([IO.Path]::IsPathRooted($Path)) { return $Path }
    return (Join-Path $repo $Path)
}

function Assert-File([string]$Path) {
    if (-not (Test-Path -LiteralPath $Path -PathType Leaf)) {
        throw "Required file is missing: $Path"
    }
}

function Invoke-DemoStep([string]$Name, [string]$Program, [string[]]$Arguments) {
    Write-Host "`n$Name"
    & $Program @Arguments | Tee-Object -FilePath (Join-Path $run "$Name.log")
    if ($LASTEXITCODE -ne 0) {
        throw "$Name failed with exit code $LASTEXITCODE. Run directory: $run"
    }
}

$optimizer = Get-RepoPath (Join-Path $OptimizerBuild 'cpu-baseline/cpu_baseline.exe')
$exporter = Get-RepoPath (Join-Path $OptimizerBuild 'visualization/kttsp_export_orbits.exe')
$viewer = Get-RepoPath (Join-Path $ViewerBuild 'visualization/kttsp_orbit_viewer.exe')
$instance = Join-Path $repo 'data/easy.kttsp'
Assert-File $optimizer
Assert-File $exporter
Assert-File $instance
if (-not $NoLaunch) { Assert-File $viewer }

$options = @(
    '--assembly-seed', '7', '--timing-seed', '0', '--matrix-calls', '1204224',
    '--matrix-flight-days', '8', '--attempts', '1000', '--repairs', '6', '--unknown', '0',
    '--shortlist', '1', '--schedule-calls', '4000000', '--bands', '32',
    '--refinement-percent', '50', '--flight-scale', '2', '--cache-capacity', '32768'
)
if ($Backend -eq 'hybrid') {
    if (-not $CudaWorker) { throw 'Hybrid mode requires -CudaWorker DLL.' }
    $worker = Get-RepoPath $CudaWorker
    Assert-File $worker
    $options += @('--backend', 'hybrid', '--cuda-worker', $worker, '--cuda-stages', 'matrix',
                  '--matrix-batching', 'adaptive', '--matrix-gpu-min-batch', '4096')
} elseif ($CudaWorker) {
    throw '-CudaWorker is only used with -Backend hybrid.'
}

$stamp = Get-Date -Format 'yyyyMMdd-HHmmss'
$tag = [Guid]::NewGuid().ToString('N').Substring(0, 8)
$run = Join-Path $repo "build/project-demo/$Backend-$stamp-$tag"
New-Item -ItemType Directory -Path $run | Out-Null
$solution = Join-Path $run 'easy.sol'
$scene = Join-Path $run 'easy.orbits'
Write-Host "Backend: $Backend"
Write-Host "Run directory: $run"

Invoke-DemoStep 'solve' $optimizer (@('solve', $instance, $solution) + $options)
Invoke-DemoStep 'validate-strict' $optimizer @('validate', $instance, $solution)
Invoke-DemoStep 'export-mission' $exporter @('export-mission', $instance, $solution, $scene)

$hash = (Get-FileHash -LiteralPath $solution -Algorithm SHA256).Hash
$launch = "& '{0}' '{1}'" -f $viewer.Replace("'", "''"), $scene.Replace("'", "''")
Write-Host "`nSolution: $solution"
Write-Host "SHA-256: $hash"
Write-Host "Scene: $scene"
Write-Host 'Strict CPU validation passed. Mission statistics are in export-mission.log.'
Write-Host "Viewer command: $launch"
if (-not $NoLaunch) {
    & $viewer $scene
    if ($LASTEXITCODE -ne 0) { throw "Viewer failed with exit code $LASTEXITCODE." }
}
