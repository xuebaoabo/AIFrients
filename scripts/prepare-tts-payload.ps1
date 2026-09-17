[CmdletBinding()]
param(
    [Parameter(Mandatory = $true)]
    [string] $PythonRoot,

    [Parameter(Mandatory = $true)]
    [string] $SitePackages,

    [Parameter(Mandatory = $true)]
    [string] $BenchmarkDirectory,

    [Parameter(Mandatory = $true)]
    [string] $VoiceWav,

    [Parameter(Mandatory = $true)]
    [string] $BenchmarkLicensePath,

    [Parameter(Mandatory = $true)]
    [string] $VoiceLicensePath,

    [ValidatePattern('^[A-Za-z0-9_.:-]{0,80}$')]
    [string] $StatusPrefix = ''
)

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'
$OutputEncoding = [Console]::OutputEncoding = [System.Text.UTF8Encoding]::new($false)

function Write-PreparationStage {
    param([string] $Stage, [string] $Message)
    if (-not [string]::IsNullOrEmpty($StatusPrefix)) {
        Write-Host ($StatusPrefix + ([ordered]@{
            stage = $Stage; message = $Message; progress = $null
        } | ConvertTo-Json -Compress))
    }
}

$maximumPackageEntryCount = 65536
$requiredBenchmarkFiles = @(
    'fast_talker.py',
    'fast_code_predictor.py',
    'streaming_codec.py'
)
$referenceText = 'Okay. Yeah. I resent you. I love you. I respect you. But you know what? You blew it! And thanks to you.'

function Get-NormalizedDirectoryPath {
    param(
        [Parameter(Mandatory = $true)]
        [string] $Path
    )

    $trailingSeparators = [char[]] @(
        [System.IO.Path]::DirectorySeparatorChar,
        [System.IO.Path]::AltDirectorySeparatorChar)
    return [System.IO.Path]::GetFullPath($Path).TrimEnd($trailingSeparators)
}

function Find-RepositoryRoot {
    param(
        [Parameter(Mandatory = $true)]
        [string] $StartDirectory
    )

    $currentDirectory = [System.IO.DirectoryInfo]::new(
        (Get-NormalizedDirectoryPath -Path $StartDirectory))
    while ($null -ne $currentDirectory) {
        if ((Test-Path -LiteralPath (Join-Path $currentDirectory.FullName 'CMakeLists.txt') -PathType Leaf) -and
            (Test-Path -LiteralPath (Join-Path $currentDirectory.FullName 'apps\character-host') -PathType Container)) {
            return Get-NormalizedDirectoryPath -Path $currentDirectory.FullName
        }
        $currentDirectory = $currentDirectory.Parent
    }
    throw "Repository root could not be found from '$StartDirectory'."
}

function Assert-RegularFile {
    param(
        [Parameter(Mandatory = $true)]
        [string] $Path,

        [Parameter(Mandatory = $true)]
        [string] $Description
    )

    if (-not (Test-Path -LiteralPath $Path -PathType Leaf)) {
        throw "$Description is missing: '$Path'."
    }
    if ((Get-Item -LiteralPath $Path -Force).Length -le 0) {
        throw "$Description is empty: '$Path'."
    }
}

function Assert-NoReparsePointInTree {
    param(
        [Parameter(Mandatory = $true)]
        [string] $RootPath
    )

    $root = Get-Item -LiteralPath $RootPath -Force -ErrorAction Stop
    if (($root.Attributes -band [System.IO.FileAttributes]::ReparsePoint) -ne 0) {
        throw "Refusing to use a reparse-point source: '$RootPath'."
    }
    if (-not $root.PSIsContainer) {
        return
    }
    $reparsePoint = Get-ChildItem -LiteralPath $root.FullName -Recurse -Force -ErrorAction Stop |
        Where-Object { ($_.Attributes -band [System.IO.FileAttributes]::ReparsePoint) -ne 0 } |
        Select-Object -First 1
    if ($null -ne $reparsePoint) {
        throw "Refusing to copy a source tree containing a reparse point: '$($reparsePoint.FullName)'."
    }
}

function Test-ExcludedRelativePath {
    param(
        [Parameter(Mandatory = $true)]
        [string] $RelativePath,

        [Parameter(Mandatory = $true)]
        [AllowEmptyCollection()]
        [string[]] $ExcludedPrefixes
    )

    foreach ($prefix in $ExcludedPrefixes) {
        if ($RelativePath.Equals($prefix, [System.StringComparison]::OrdinalIgnoreCase) -or
            $RelativePath.StartsWith($prefix + '\', [System.StringComparison]::OrdinalIgnoreCase)) {
            return $true
        }
    }
    return $false
}

function Copy-FilteredTree {
    param(
        [Parameter(Mandatory = $true)]
        [string] $SourceRoot,

        [Parameter(Mandatory = $true)]
        [string] $DestinationRoot,

        [string[]] $ExcludedPrefixes = @()
    )

    $normalizedSource = Get-NormalizedDirectoryPath -Path $SourceRoot
    $sourcePrefix = $normalizedSource + [System.IO.Path]::DirectorySeparatorChar
    foreach ($sourceFile in Get-ChildItem -LiteralPath $normalizedSource -Recurse -Force -File -ErrorAction Stop) {
        $relativePath = $sourceFile.FullName.Substring($sourcePrefix.Length)
        if ((Test-ExcludedRelativePath -RelativePath $relativePath -ExcludedPrefixes $ExcludedPrefixes) -or
            $relativePath -match '(^|[\\/])__pycache__([\\/]|$)' -or
            $sourceFile.Name -match '\.py[co]$') {
            continue
        }
        $destinationPath = Join-Path $DestinationRoot $relativePath
        $destinationParent = Split-Path -Parent $destinationPath
        if (-not (Test-Path -LiteralPath $destinationParent -PathType Container)) {
            New-Item -ItemType Directory -Path $destinationParent -Force | Out-Null
        }
        Copy-Item -LiteralPath $sourceFile.FullName -Destination $destinationPath -Force
    }
}

function Assert-PortableSitePackages {
    param(
        [Parameter(Mandatory = $true)]
        [string] $RootPath
    )

    $eggLink = Get-ChildItem -LiteralPath $RootPath -Recurse -Force -File |
        Where-Object { $_.Extension -eq '.egg-link' } |
        Select-Object -First 1
    if ($null -ne $eggLink) {
        throw "Editable .egg-link dependency is not portable: '$($eggLink.FullName)'."
    }

    foreach ($pthFile in Get-ChildItem -LiteralPath $RootPath -Recurse -Force -File -Filter '*.pth') {
        foreach ($line in Get-Content -LiteralPath $pthFile.FullName) {
            $trimmed = $line.Trim()
            if ($trimmed.Length -eq 0 -or $trimmed.StartsWith('#')) {
                continue
            }
            if ($trimmed.StartsWith('import ')) {
                if ($pthFile.Name -ne 'distutils-precedence.pth' -or
                    $trimmed -notmatch '_distutils_hack') {
                    throw "Executable .pth dependency is not an approved portable shim: '$($pthFile.FullName)'."
                }
                continue
            }
            if ([System.IO.Path]::IsPathRooted($trimmed) -or $trimmed -match '^(file:|[A-Za-z]+://)') {
                throw "Absolute or external path in .pth is not portable: '$($pthFile.FullName)'."
            }
            $relativeDependency = [System.IO.Path]::GetFullPath((Join-Path $RootPath $trimmed))
            $sitePackagesPrefix = (Get-NormalizedDirectoryPath -Path $RootPath) + [System.IO.Path]::DirectorySeparatorChar
            if (-not $relativeDependency.StartsWith($sitePackagesPrefix, [System.StringComparison]::OrdinalIgnoreCase) -or
                -not (Test-Path -LiteralPath $relativeDependency)) {
                throw "Relative .pth dependency is missing or escapes site-packages: '$($pthFile.FullName)'."
            }
        }
    }

    $localDirectUrl = Get-ChildItem -LiteralPath $RootPath -Recurse -Force -File -Filter 'direct_url.json' |
        Where-Object { (Get-Content -LiteralPath $_.FullName -Raw) -match '"url"\s*:\s*"file:' } |
        Select-Object -First 1
    if ($null -ne $localDirectUrl) {
        throw "Local editable/direct dependency is not portable: '$($localDirectUrl.FullName)'."
    }
}

function Get-InstalledDistributions {
    param(
        [Parameter(Mandatory = $true)]
        [string] $RootPath
    )

    $distributions = @()
    foreach ($metadataPath in Get-ChildItem -LiteralPath $RootPath -Directory -Force -Filter '*.dist-info' |
        ForEach-Object { Join-Path $_.FullName 'METADATA' } |
        Where-Object { Test-Path -LiteralPath $_ -PathType Leaf }) {
        $name = $null
        $version = $null
        foreach ($line in Get-Content -LiteralPath $metadataPath) {
            if ($null -eq $name -and $line.StartsWith('Name: ')) {
                $name = $line.Substring(6).Trim()
            } elseif ($null -eq $version -and $line.StartsWith('Version: ')) {
                $version = $line.Substring(9).Trim()
            }
            if ($null -ne $name -and $null -ne $version) {
                break
            }
        }
        if ($null -eq $name -or $null -eq $version) {
            throw "Distribution metadata is incomplete: '$metadataPath'."
        }
        $distributions += [ordered]@{ name = $name; version = $version }
    }
    return @($distributions | Sort-Object { $_.name })
}

function Assert-CoreDistributionVersion {
    param(
        [Parameter(Mandatory = $true)]
        [object[]] $Distributions,

        [Parameter(Mandatory = $true)]
        [string] $Name,

        [Parameter(Mandatory = $true)]
        [string] $Version
    )

    $match = $Distributions | Where-Object { $_.name -eq $Name -and $_.version -eq $Version }
    if ($null -eq $match) {
        throw "Required frozen dependency '$Name==$Version' was not found in the supplied site-packages."
    }
}

function Invoke-TtsPayloadPreparation {
    $repositoryRoot = Find-RepositoryRoot -StartDirectory $PSScriptRoot
    $buildRoot = Get-NormalizedDirectoryPath -Path (Join-Path $repositoryRoot 'build')
    $outputRoot = Get-NormalizedDirectoryPath -Path (Join-Path $buildRoot 'external-alpha\tts-payload')
    $expectedOutputRoot = [System.IO.Path]::GetFullPath(
        (Join-Path $repositoryRoot 'build\external-alpha\tts-payload'))
    if (-not $outputRoot.Equals($expectedOutputRoot, [System.StringComparison]::OrdinalIgnoreCase)) {
        throw "Refusing to prepare an unexpected output directory: '$outputRoot'."
    }

    Write-PreparationStage -Stage 'preflight' -Message 'Checking runtime and reference sources'
    $normalizedPythonRoot = Get-NormalizedDirectoryPath -Path $PythonRoot
    $normalizedSitePackages = Get-NormalizedDirectoryPath -Path $SitePackages
    $normalizedBenchmarkDirectory = Get-NormalizedDirectoryPath -Path $BenchmarkDirectory
    foreach ($sourceRoot in @(
        $normalizedPythonRoot,
        $normalizedSitePackages,
        $normalizedBenchmarkDirectory)) {
        if (-not (Test-Path -LiteralPath $sourceRoot -PathType Container)) {
            throw "Required source directory is missing: '$sourceRoot'."
        }
        Assert-NoReparsePointInTree -RootPath $sourceRoot
    }

    $normalizedVoiceWav = [System.IO.Path]::GetFullPath($VoiceWav)
    $normalizedBenchmarkLicense = [System.IO.Path]::GetFullPath($BenchmarkLicensePath)
    $normalizedVoiceLicense = [System.IO.Path]::GetFullPath($VoiceLicensePath)
    Assert-RegularFile -Path (Join-Path $normalizedPythonRoot 'python.exe') -Description 'Private Python executable'
    Assert-RegularFile -Path (Join-Path $normalizedPythonRoot 'python312.dll') -Description 'Python 3.12 runtime DLL'
    Assert-RegularFile -Path (Join-Path $normalizedPythonRoot 'LICENSE.txt') -Description 'Python license'
    Assert-RegularFile -Path $normalizedVoiceWav -Description 'Xiaomian reference WAV'
    Assert-RegularFile -Path $normalizedBenchmarkLicense -Description 'Benchmark algorithm license/provenance file'
    Assert-RegularFile -Path $normalizedVoiceLicense -Description 'Voice reference license/provenance file'
    foreach ($licensePath in @($normalizedBenchmarkLicense, $normalizedVoiceLicense)) {
        if ([System.IO.Path]::GetExtension($licensePath) -notin @('.txt', '.md')) {
            throw "License/provenance input must be a text or Markdown file: '$licensePath'."
        }
    }
    Assert-NoReparsePointInTree -RootPath $normalizedVoiceWav
    Assert-NoReparsePointInTree -RootPath $normalizedBenchmarkLicense
    Assert-NoReparsePointInTree -RootPath $normalizedVoiceLicense
    Assert-PortableSitePackages -RootPath $normalizedSitePackages

    $distributions = @(Get-InstalledDistributions -RootPath $normalizedSitePackages)
    Assert-CoreDistributionVersion -Distributions $distributions -Name 'qwen-tts' -Version '0.1.1'
    Assert-CoreDistributionVersion -Distributions $distributions -Name 'transformers' -Version '4.57.3'
    Assert-CoreDistributionVersion -Distributions $distributions -Name 'torch' -Version '2.12.0+rocm7.14.0'
    Assert-RegularFile -Path (Join-Path $normalizedSitePackages 'qwen_tts-0.1.1.dist-info\licenses\LICENSE') -Description 'Qwen TTS package license'

    foreach ($fileName in $requiredBenchmarkFiles) {
        Assert-RegularFile -Path (Join-Path $normalizedBenchmarkDirectory $fileName) -Description 'Required parity algorithm'
    }

    $estimatedSourceBytes = 0L
    foreach ($sourceRoot in @($normalizedPythonRoot, $normalizedSitePackages)) {
        $estimatedSourceBytes += (Get-ChildItem -LiteralPath $sourceRoot -Recurse -Force -File |
            Measure-Object -Property Length -Sum).Sum
    }
    $estimatedSourceBytes += (Get-Item -LiteralPath $normalizedVoiceWav).Length
    $requiredFreeBytes = $estimatedSourceBytes + 1GB
    $outputDrive = [System.IO.DriveInfo]::new([System.IO.Path]::GetPathRoot($outputRoot))
    if ($outputDrive.AvailableFreeSpace -lt $requiredFreeBytes) {
        throw "Insufficient free space to prepare the TTS payload. Required at least $requiredFreeBytes bytes on '$($outputDrive.Name)'."
    }

    # Only this fixed script-owned staging may be rebuilt. Reject source overlap
    # and linked ancestors before deleting old staging (including old models).
    $outputPrefix = $outputRoot + [System.IO.Path]::DirectorySeparatorChar
    foreach ($sourcePath in @($normalizedPythonRoot, $normalizedSitePackages,
        $normalizedBenchmarkDirectory, $normalizedVoiceWav,
        $normalizedBenchmarkLicense, $normalizedVoiceLicense)) {
        if ($sourcePath.Equals($outputRoot, [System.StringComparison]::OrdinalIgnoreCase) -or
            $sourcePath.StartsWith($outputPrefix, [System.StringComparison]::OrdinalIgnoreCase) -or
            $outputRoot.StartsWith($sourcePath + '\', [System.StringComparison]::OrdinalIgnoreCase)) {
            throw "Source and owned staging must not overlap: '$sourcePath'."
        }
    }
    $ancestor = [System.IO.DirectoryInfo]::new($outputRoot)
    while ($null -ne $ancestor) {
        if ($ancestor.Exists -and ($ancestor.Attributes -band [System.IO.FileAttributes]::ReparsePoint) -ne 0) {
            throw "Refusing linked staging ancestor: '$($ancestor.FullName)'."
        }
        $ancestor = $ancestor.Parent
    }
    if (Test-Path -LiteralPath $outputRoot) {
        if (-not (Test-Path -LiteralPath $outputRoot -PathType Container)) {
            throw "Expected the payload output to be a directory: '$outputRoot'."
        }
        Assert-NoReparsePointInTree -RootPath $outputRoot
        Remove-Item -LiteralPath $outputRoot -Recurse -Force
    }
    New-Item -ItemType Directory -Path $outputRoot -Force | Out-Null

    Write-PreparationStage -Stage 'python' -Message 'Preparing the private Python runtime and dependencies'
    $pythonDestination = Join-Path $outputRoot 'runtime\python'
    Copy-FilteredTree -SourceRoot $normalizedPythonRoot -DestinationRoot $pythonDestination -ExcludedPrefixes @('Lib\site-packages', 'pyvenv.cfg')
    Copy-FilteredTree -SourceRoot $normalizedSitePackages -DestinationRoot (Join-Path $pythonDestination 'Lib\site-packages')

    Write-PreparationStage -Stage 'algorithms' -Message 'Preparing voice algorithms'
    $benchmarkDestination = Join-Path $outputRoot 'runtime\tts\benchmark'
    New-Item -ItemType Directory -Path $benchmarkDestination -Force | Out-Null
    foreach ($fileName in $requiredBenchmarkFiles) {
        Copy-Item -LiteralPath (Join-Path $normalizedBenchmarkDirectory $fileName) -Destination (Join-Path $benchmarkDestination $fileName)
    }

    Write-PreparationStage -Stage 'voice' -Message 'Preparing reference audio and license records'
    $voiceDestination = Join-Path $outputRoot 'runtime\tts\voices\xiaomian'
    New-Item -ItemType Directory -Path $voiceDestination -Force | Out-Null
    Copy-Item -LiteralPath $normalizedVoiceWav -Destination (Join-Path $voiceDestination 'clone_2.wav')
    Set-Content -LiteralPath (Join-Path $voiceDestination 'reference.txt') -Value $referenceText -Encoding UTF8

    $licenseDestination = Join-Path $outputRoot 'licenses'
    New-Item -ItemType Directory -Path $licenseDestination -Force | Out-Null
    Copy-Item -LiteralPath (Join-Path $normalizedPythonRoot 'LICENSE.txt') -Destination (Join-Path $licenseDestination 'Python-3.12.10-LICENSE.txt')
    Copy-Item -LiteralPath $normalizedBenchmarkLicense -Destination (Join-Path $licenseDestination 'Parity-Algorithms-LICENSE.txt')
    Copy-Item -LiteralPath $normalizedVoiceLicense -Destination (Join-Path $licenseDestination 'Xiaomian-Voice-LICENSE.txt')

    Write-PreparationStage -Stage 'hashing' -Message 'Hashing the prepared runtime files'
    $payloadFiles = @(Get-ChildItem -LiteralPath $outputRoot -Recurse -Force -File)
    if ($payloadFiles.Count -ge $maximumPackageEntryCount) {
        throw "TTS payload alone has $($payloadFiles.Count) files and cannot fit the package limit of $maximumPackageEntryCount entries."
    }
    $payloadBytes = ($payloadFiles | Measure-Object -Property Length -Sum).Sum
    $outputPrefix = $outputRoot + [System.IO.Path]::DirectorySeparatorChar
    $fileRecords = @($payloadFiles | Sort-Object FullName | ForEach-Object {
        [ordered]@{
            path = $_.FullName.Substring($outputPrefix.Length).Replace('\', '/')
            length = $_.Length
            sha256 = (Get-FileHash -LiteralPath $_.FullName -Algorithm SHA256).Hash.ToLowerInvariant()
        }
    })
    $manifest = [ordered]@{
        formatVersion = 2
        pythonVersion = '3.12.10'
        backendEvidence = 'torch 2.12.0+rocm7.14.0; runtime device string remains cuda:0'
        modelDistribution = 'external-user-owned'
        recommendedModel = 'Qwen/Qwen3-TTS-12Hz-1.7B-Base'
        modelUrl = 'https://huggingface.co/Qwen/Qwen3-TTS-12Hz-1.7B-Base'
        observedModelDownloadRevision = 'fd4b254389122332181a7c3db7f27e918eec64e3'
        acceptedModelSnapshotIdentity = 'pending-confirmation; local download metadata only, not weight hash verification'
        voiceProfile = 'xiaomian'
        fileCountExcludingManifest = $payloadFiles.Count
        totalBytesExcludingManifest = $payloadBytes
        distributions = $distributions
        files = $fileRecords
    }
    $manifest | ConvertTo-Json -Depth 6 | Set-Content -LiteralPath (Join-Path $outputRoot 'payload-manifest.json') -Encoding UTF8

    Write-PreparationStage -Stage 'complete' -Message 'The voice runtime payload is ready'
    Write-Host "Prepared TTS payload: $outputRoot"
    Write-Host "Files (before manifest): $($payloadFiles.Count)"
    Write-Host "Bytes (before manifest): $payloadBytes"
    $manifestBytes = (Get-Item -LiteralPath (Join-Path $outputRoot 'payload-manifest.json')).Length
    Write-Host ("Prepared total including manifest: {0} files, {1} bytes" -f ($payloadFiles.Count + 1), ($payloadBytes + $manifestBytes))
    foreach ($component in @('runtime\python', 'runtime\tts\benchmark', 'runtime\tts\voices', 'licenses')) {
        $componentFiles = @(Get-ChildItem -LiteralPath (Join-Path $outputRoot $component) -Recurse -Force -File)
        Write-Host ("{0}: {1} files, {2} bytes" -f $component, $componentFiles.Count,
            ($componentFiles | Measure-Object -Property Length -Sum).Sum)
    }
    Write-Host 'Model weights, tokenizer and model configs are external; download the complete official model separately.'
    Write-Host 'This is a structural snapshot only; it does not prove model loading or audible playback.'
}

try {
    Invoke-TtsPayloadPreparation
} catch {
    [Console]::Error.WriteLine("ERROR: $($_.Exception.Message)")
    exit 1
}
