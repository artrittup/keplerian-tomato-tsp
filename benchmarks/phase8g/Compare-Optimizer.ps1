param(
    [Parameter(Mandatory = $true)][string]$Optimizer,
    [Parameter(Mandatory = $true)][string]$Worker,
    [Parameter(Mandatory = $true)][string]$OutputDirectory,
    [string]$Instance = "data/easy.kttsp",
    [ValidateRange(1, 20)][int]$Repetitions = 3,
    [ValidateRange(1, 262144)][int]$BatchCapacity = 65536,
    [ValidateRange(1, 262144)][int]$MinimumGpuBatch = 65536,
    [ValidateSet("coarse", "adaptive")][string]$MatrixBatching = "coarse",
    [ValidateRange(1, 262144)][int]$MatrixMinimumGpuBatch = $MinimumGpuBatch
)

$ErrorActionPreference = "Stop"
if ($MinimumGpuBatch -gt $BatchCapacity -or $MatrixMinimumGpuBatch -gt $BatchCapacity) {
    throw "GPU minimum exceeds batch capacity"
}
if (Test-Path -LiteralPath $OutputDirectory) { throw "Use a fresh output directory" }
$Optimizer = (Resolve-Path -LiteralPath $Optimizer).Path
$Worker = (Resolve-Path -LiteralPath $Worker).Path
$Instance = (Resolve-Path -LiteralPath $Instance).Path
$OutputDirectory = (New-Item -ItemType Directory -Path $OutputDirectory).FullName

$rows = foreach ($index in 0..($Repetitions - 1)) {
    $modes = if ($index % 2 -eq 0) { @("cpu", "hybrid") } else { @("hybrid", "cpu") }
    foreach ($mode in $modes) {
        $prefix = Join-Path $OutputDirectory "$index-$mode"
        $arguments = @("solve", $Instance, "$prefix.sol", "--backend", $mode)
        if ($mode -eq "hybrid") {
            $arguments += @("--cuda-worker", $Worker, "--batch-capacity", $BatchCapacity,
                            "--gpu-min-batch", $MinimumGpuBatch, "--matrix-batching", $MatrixBatching,
                            "--matrix-gpu-min-batch", $MatrixMinimumGpuBatch)
        }
        $watch = [Diagnostics.Stopwatch]::StartNew()
        & $Optimizer @arguments > "$prefix.log"
        $watch.Stop()
        if ($LASTEXITCODE -ne 0) { throw "$mode run $index failed (exit $LASTEXITCODE). See $prefix.log." }
        $fields = @{}
        Get-Content -LiteralPath "$prefix.log" | ForEach-Object {
            if ($_ -match "^([^=]+)=(.*)$") { $fields[$Matches[1]] = $Matches[2] }
        }
        if ($fields["status"] -ne "ok") { throw "$mode run $index did not export a strictly validated solution" }
        Write-Host "$mode run $index took $($watch.Elapsed.TotalSeconds) seconds"
        [pscustomobject]@{
            run = $index
            backend = $mode
            wall_seconds = $watch.Elapsed.TotalSeconds
            parse_seconds = $fields["seconds.parse"]
            matrix_seconds = $fields["seconds.matrix"]
            assembly_seconds = $fields["seconds.assembly"]
            schedule_seconds = $fields["seconds.schedule"]
            validation_seconds = $fields["seconds.final_validation"]
            logical_calls = $fields["orbital.total"]
            gpu_calls = $fields["orbital.gpu"]
            cpu_calls = if ($mode -eq "cpu") { $fields["orbital.total"] } else { $fields["orbital.cpu"] }
            physical_calls = if ($mode -eq "cpu") { $fields["orbital.total"] } else { $fields["orbital.physical_total"] }
            mission_days = $fields["completion.days"]
            exceptions = $fields["exceptions"]
            sha256 = (Get-FileHash -LiteralPath "$prefix.sol" -Algorithm SHA256).Hash
        }
    }
}
$rows | Export-Csv -NoTypeInformation -Path (Join-Path $OutputDirectory "summary.csv")
$rows | Format-Table backend, run, wall_seconds, matrix_seconds, schedule_seconds, logical_calls, mission_days
