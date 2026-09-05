[CmdletBinding()]
param()

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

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
        $candidateRoot = $currentDirectory.FullName
        $hasTopLevelCMake = Test-Path -LiteralPath (Join-Path $candidateRoot 'CMakeLists.txt') -PathType Leaf
        $hasCharacterHost = Test-Path -LiteralPath (Join-Path $candidateRoot 'apps\character-host') -PathType Container

        if ($hasTopLevelCMake -and $hasCharacterHost) {
            return Get-NormalizedDirectoryPath -Path $candidateRoot
        }

        $currentDirectory = $currentDirectory.Parent
    }

    throw "Repository root could not be found from '$StartDirectory'."
}

function Get-ProductVersion {
    param(
        [Parameter(Mandatory = $true)]
        [string] $TopLevelCMakePath
    )

    $cmakeSource = Get-Content -LiteralPath $TopLevelCMakePath -Raw
    $versionPattern = '(?im)^\s*project\s*\(\s*AIFriendsNext\s+VERSION\s+(?<version>[0-9]+\.[0-9]+\.[0-9]+)\s+LANGUAGES\s+CXX\s*\)\s*$'
    $versionMatches = [System.Text.RegularExpressions.Regex]::Matches($cmakeSource, $versionPattern)

    if ($versionMatches.Count -ne 1) {
        throw "Expected exactly one 'project(AIFriendsNext VERSION <major.minor.patch> LANGUAGES CXX)' declaration in '$TopLevelCMakePath'."
    }

    $productVersion = $versionMatches[0].Groups['version'].Value
    foreach ($component in $productVersion.Split('.')) {
        $componentValue = [int] $component
        if ($componentValue -gt 65535) {
            throw "Version component '$component' in '$productVersion' exceeds the Windows version limit of 65535."
        }
    }

    return $productVersion
}

function Get-RequiredApplicationPath {
    param(
        [Parameter(Mandatory = $true)]
        [string] $Name
    )

    $command = Get-Command -Name $Name -CommandType Application -ErrorAction SilentlyContinue |
        Select-Object -First 1

    if ($null -eq $command) {
        throw "Required command '$Name' was not found on PATH."
    }

    return [System.IO.Path]::GetFullPath($command.Source)
}

function Invoke-CheckedNativeCommand {
    param(
        [Parameter(Mandatory = $true)]
        [string] $FilePath,

        [Parameter(Mandatory = $true)]
        [string[]] $ArgumentList,

        [Parameter(Mandatory = $true)]
        [string] $Description
    )

    $displayArguments = foreach ($argument in $ArgumentList) {
        if ($argument -match '\s') {
            '"{0}"' -f $argument
        } else {
            $argument
        }
    }

    Write-Host ("> {0} {1}" -f $FilePath, ($displayArguments -join ' '))
    & $FilePath @ArgumentList
    $nativeExitCode = $LASTEXITCODE

    if ($nativeExitCode -ne 0) {
        throw "$Description failed with exit code $nativeExitCode."
    }
}

function Assert-NoReparsePointInPath {
    param(
        [Parameter(Mandatory = $true)]
        [string] $RepositoryRoot,

        [Parameter(Mandatory = $true)]
        [string] $TargetPath
    )

    $normalizedRoot = Get-NormalizedDirectoryPath -Path $RepositoryRoot
    $normalizedTarget = [System.IO.Path]::GetFullPath($TargetPath)
    $rootPrefix = $normalizedRoot + [System.IO.Path]::DirectorySeparatorChar

    if (-not $normalizedTarget.StartsWith($rootPrefix, [System.StringComparison]::OrdinalIgnoreCase)) {
        throw "Refusing to inspect a path outside the repository: '$normalizedTarget'."
    }

    $pathsToInspect = @($normalizedRoot)
    $relativeTarget = $normalizedTarget.Substring($rootPrefix.Length)
    $currentPath = $normalizedRoot
    $directorySeparators = [char[]] @(
        [System.IO.Path]::DirectorySeparatorChar,
        [System.IO.Path]::AltDirectorySeparatorChar)

    foreach ($segment in $relativeTarget.Split($directorySeparators)) {
        if ([string]::IsNullOrWhiteSpace($segment)) {
            continue
        }

        $currentPath = Join-Path $currentPath $segment
        $pathsToInspect += $currentPath
    }

    foreach ($pathToInspect in $pathsToInspect) {
        if (-not (Test-Path -LiteralPath $pathToInspect)) {
            continue
        }

        $item = Get-Item -LiteralPath $pathToInspect -Force
        if (($item.Attributes -band [System.IO.FileAttributes]::ReparsePoint) -ne 0) {
            throw "Refusing to operate through a reparse point: '$pathToInspect'."
        }
    }
}

function Assert-NoReparsePointInDirectoryTree {
    param(
        [Parameter(Mandatory = $true)]
        [string] $RootPath
    )

    $rootDirectory = Get-Item -LiteralPath $RootPath -Force -ErrorAction Stop
    $pendingDirectories = [System.Collections.Stack]::new()
    $pendingDirectories.Push($rootDirectory)

    while ($pendingDirectories.Count -gt 0) {
        $currentDirectory = $pendingDirectories.Pop()
        $children = @(Get-ChildItem -LiteralPath $currentDirectory.FullName -Force -ErrorAction Stop)

        foreach ($child in $children) {
            if (($child.Attributes -band [System.IO.FileAttributes]::ReparsePoint) -ne 0) {
                throw "Refusing to operate on a directory tree containing a reparse point: '$($child.FullName)'."
            }

            if ($child.PSIsContainer) {
                $pendingDirectories.Push($child)
            }
        }
    }
}

function Assert-ExpectedBuildPath {
    param(
        [Parameter(Mandatory = $true)]
        [string] $RepositoryRoot,

        [Parameter(Mandatory = $true)]
        [string] $BuildRoot,

        [Parameter(Mandatory = $true)]
        [string] $TargetPath,

        [Parameter(Mandatory = $true)]
        [string] $ExpectedPath
    )

    $normalizedBuildRoot = Get-NormalizedDirectoryPath -Path $BuildRoot
    $normalizedTarget = [System.IO.Path]::GetFullPath($TargetPath)
    $normalizedExpected = [System.IO.Path]::GetFullPath($ExpectedPath)
    $buildPrefix = $normalizedBuildRoot + [System.IO.Path]::DirectorySeparatorChar

    if (-not $normalizedTarget.Equals($normalizedExpected, [System.StringComparison]::OrdinalIgnoreCase)) {
        throw "Refusing to operate on unexpected path '$normalizedTarget'; expected '$normalizedExpected'."
    }

    if (-not $normalizedTarget.StartsWith($buildPrefix, [System.StringComparison]::OrdinalIgnoreCase)) {
        throw "Refusing to operate outside the repository build directory: '$normalizedTarget'."
    }

    Assert-NoReparsePointInPath -RepositoryRoot $RepositoryRoot -TargetPath $normalizedTarget
}

function Remove-KnownBuildDirectory {
    param(
        [Parameter(Mandatory = $true)]
        [string] $RepositoryRoot,

        [Parameter(Mandatory = $true)]
        [string] $BuildRoot,

        [Parameter(Mandatory = $true)]
        [string] $TargetPath,

        [Parameter(Mandatory = $true)]
        [string] $ExpectedPath
    )

    Assert-ExpectedBuildPath -RepositoryRoot $RepositoryRoot -BuildRoot $BuildRoot -TargetPath $TargetPath -ExpectedPath $ExpectedPath

    if (-not (Test-Path -LiteralPath $TargetPath)) {
        return
    }

    if (-not (Test-Path -LiteralPath $TargetPath -PathType Container)) {
        throw "Refusing to delete '$TargetPath' because it is not a directory."
    }

    Assert-NoReparsePointInDirectoryTree -RootPath $TargetPath

    Write-Host "Removing old staging: $TargetPath"
    Remove-Item -LiteralPath $TargetPath -Recurse -Force -ErrorAction Stop

    if (Test-Path -LiteralPath $TargetPath) {
        throw "Failed to remove old staging directory '$TargetPath'."
    }
}

function Initialize-KnownBuildDirectory {
    param(
        [Parameter(Mandatory = $true)]
        [string] $RepositoryRoot,

        [Parameter(Mandatory = $true)]
        [string] $BuildRoot,

        [Parameter(Mandatory = $true)]
        [string] $TargetPath,

        [Parameter(Mandatory = $true)]
        [string] $ExpectedPath
    )

    Assert-ExpectedBuildPath -RepositoryRoot $RepositoryRoot -BuildRoot $BuildRoot -TargetPath $TargetPath -ExpectedPath $ExpectedPath

    if (Test-Path -LiteralPath $TargetPath) {
        if (-not (Test-Path -LiteralPath $TargetPath -PathType Container)) {
            throw "Expected a build output directory at '$TargetPath'."
        }

        return
    }

    New-Item -ItemType Directory -Path $TargetPath -ErrorAction Stop | Out-Null
    Assert-NoReparsePointInPath -RepositoryRoot $RepositoryRoot -TargetPath $TargetPath
}

function Remove-KnownBuildFile {
    param(
        [Parameter(Mandatory = $true)]
        [string] $RepositoryRoot,

        [Parameter(Mandatory = $true)]
        [string] $BuildRoot,

        [Parameter(Mandatory = $true)]
        [string] $TargetPath,

        [Parameter(Mandatory = $true)]
        [string] $ExpectedPath
    )

    Assert-ExpectedBuildPath -RepositoryRoot $RepositoryRoot -BuildRoot $BuildRoot -TargetPath $TargetPath -ExpectedPath $ExpectedPath

    if (-not (Test-Path -LiteralPath $TargetPath)) {
        return
    }

    if (-not (Test-Path -LiteralPath $TargetPath -PathType Leaf)) {
        throw "Refusing to delete '$TargetPath' because it is not a file."
    }

    Write-Host "Removing old installer: $TargetPath"
    Remove-Item -LiteralPath $TargetPath -Force -ErrorAction Stop
}

function Assert-RequiredStagingFile {
    param(
        [Parameter(Mandatory = $true)]
        [string] $StagingRoot,

        [Parameter(Mandatory = $true)]
        [string] $RelativePath
    )

    $requiredPath = Join-Path $StagingRoot $RelativePath
    if (-not (Test-Path -LiteralPath $requiredPath -PathType Leaf)) {
        throw "Required staging file is missing: '$requiredPath'."
    }

    if ((Get-Item -LiteralPath $requiredPath).Length -le 0) {
        throw "Required staging file is empty: '$requiredPath'."
    }
}

function Test-InstallerStagingTree {
    param(
        [Parameter(Mandatory = $true)]
        [string] $RepositoryRoot,

        [Parameter(Mandatory = $true)]
        [string] $StagingRoot
    )

    if (-not (Test-Path -LiteralPath $StagingRoot -PathType Container)) {
        throw "CMake install staging directory was not created: '$StagingRoot'."
    }

    Assert-NoReparsePointInPath -RepositoryRoot $RepositoryRoot -TargetPath $StagingRoot
    Assert-NoReparsePointInDirectoryTree -RootPath $StagingRoot

    $requiredDirectories = @(
        'assets',
        'workers\tts',
        'control-center'
    )

    foreach ($relativeDirectory in $requiredDirectories) {
        $requiredDirectory = Join-Path $StagingRoot $relativeDirectory
        if (-not (Test-Path -LiteralPath $requiredDirectory -PathType Container)) {
            throw "Required staging directory is missing: '$requiredDirectory'."
        }
    }

    $requiredRelativeFiles = @(
        'AIFriendsCharacterHost.exe',
        'AIFriendsNextUninstaller.exe',
        'workers\tts\worker_main.py',
        'control-center\AIFriendsControlCenter.exe',
        'control-center\AIFriendsControlCenter.dll',
        'control-center\AIFriendsControlCenter.deps.json',
        'control-center\AIFriendsControlCenter.runtimeconfig.json',
        'control-center\Wpf.Ui.dll',
        'control-center\Wpf.Ui.Abstractions.dll',
        'control-center\coreclr.dll',
        'control-center\hostfxr.dll',
        'control-center\hostpolicy.dll',
        'control-center\System.Private.CoreLib.dll',
        'control-center\PresentationFramework.dll',
        'control-center\PresentationCore.dll',
        'control-center\WindowsBase.dll'
    )

    foreach ($requiredRelativeFile in $requiredRelativeFiles) {
        Assert-RequiredStagingFile -StagingRoot $StagingRoot -RelativePath $requiredRelativeFile
    }

    $runtimeConfigPath = Join-Path $StagingRoot 'control-center\AIFriendsControlCenter.runtimeconfig.json'
    $runtimeConfig = Get-Content -LiteralPath $runtimeConfigPath -Raw | ConvertFrom-Json -ErrorAction Stop
    $runtimeOptionsProperty = $runtimeConfig.PSObject.Properties['runtimeOptions']
    if ($null -eq $runtimeOptionsProperty) {
        throw 'Control Center runtime configuration has no runtimeOptions.'
    }

    $runtimeOptions = $runtimeOptionsProperty.Value
    if ($null -ne $runtimeOptions.PSObject.Properties['framework'] -or
        $null -ne $runtimeOptions.PSObject.Properties['frameworks']) {
        throw 'Control Center staging requires a self-contained publish, not an installed Desktop Runtime.'
    }

    $includedFrameworksProperty = $runtimeOptions.PSObject.Properties['includedFrameworks']
    if ($null -eq $includedFrameworksProperty) {
        throw 'Control Center staging does not declare its bundled .NET frameworks.'
    }

    $includedFrameworkNames = @($includedFrameworksProperty.Value | ForEach-Object { $_.name })
    if ($includedFrameworkNames -notcontains 'Microsoft.NETCore.App' -or
        $includedFrameworkNames -notcontains 'Microsoft.WindowsDesktop.App') {
        throw 'Control Center staging must include both .NET and Windows Desktop frameworks.'
    }

    $forbiddenRelativeFiles = @(
        'AIFriendsNextSetupStub.exe',
        'AIFriendsNextPackager.exe'
    )

    foreach ($forbiddenRelativeFile in $forbiddenRelativeFiles) {
        $forbiddenPath = Join-Path $StagingRoot $forbiddenRelativeFile
        if (Test-Path -LiteralPath $forbiddenPath) {
            throw "Build-time executable must not enter the install payload: '$forbiddenPath'."
        }
    }

    $stagedAssets = @(Get-ChildItem -LiteralPath (Join-Path $StagingRoot 'assets') -Recurse -Force -File)
    if ($stagedAssets.Count -eq 0) {
        throw "CMake install staging contains no product assets: '$StagingRoot'."
    }

    $stagedFiles = @(Get-ChildItem -LiteralPath $StagingRoot -Recurse -Force -File)
    if ($stagedFiles.Count -lt $requiredRelativeFiles.Count) {
        throw "CMake install staging contains too few files: '$StagingRoot'."
    }

    Write-Host ("Validated CMake install staging: {0} files." -f $stagedFiles.Count)
}

function Get-BuiltExecutablePath {
    param(
        [Parameter(Mandatory = $true)]
        [string] $RepositoryRoot,

        [Parameter(Mandatory = $true)]
        [string] $BuildRoot,

        [Parameter(Mandatory = $true)]
        [string] $TargetName
    )

    $executablePath = [System.IO.Path]::GetFullPath(
        (Join-Path $BuildRoot "bin\Release\$TargetName.exe"))

    Assert-NoReparsePointInPath -RepositoryRoot $RepositoryRoot -TargetPath $executablePath

    if (-not (Test-Path -LiteralPath $executablePath -PathType Leaf)) {
        throw "Release executable for target '$TargetName' was not found at '$executablePath'."
    }

    if ((Get-Item -LiteralPath $executablePath).Length -le 0) {
        throw "Release executable for target '$TargetName' is empty: '$executablePath'."
    }

    return $executablePath
}

function Invoke-InstallerBuild {
    if ([Environment]::OSVersion.Platform -ne [PlatformID]::Win32NT) {
        throw 'AI Friends Next native installer packaging requires Windows.'
    }

    $repositoryRoot = Find-RepositoryRoot -StartDirectory $PSScriptRoot
    $topLevelCMakePath = Join-Path $repositoryRoot 'CMakeLists.txt'
    $buildRoot = Get-NormalizedDirectoryPath -Path (Join-Path $repositoryRoot 'build')
    $stagingRoot = Get-NormalizedDirectoryPath -Path (Join-Path $buildRoot 'dist\Release\AIFriendsNext')
    $expectedStagingRoot = Join-Path $repositoryRoot 'build\dist\Release\AIFriendsNext'
    $installerOutputDirectory = Get-NormalizedDirectoryPath -Path (Join-Path $buildRoot 'installer')
    $expectedInstallerOutputDirectory = Join-Path $repositoryRoot 'build\installer'

    $productVersion = Get-ProductVersion -TopLevelCMakePath $topLevelCMakePath
    $cmakePath = Get-RequiredApplicationPath -Name 'cmake.exe'
    $dotnetPath = Get-RequiredApplicationPath -Name 'dotnet.exe'
    $installerFileName = "AIFriendsNext-Setup-$productVersion.exe"
    $installerPath = [System.IO.Path]::GetFullPath(
        (Join-Path $installerOutputDirectory $installerFileName))

    Write-Host "Repository root: $repositoryRoot"
    Write-Host "Product version: $productVersion"
    Write-Host "Release staging: $stagingRoot"

    Assert-NoReparsePointInPath -RepositoryRoot $repositoryRoot -TargetPath $buildRoot
    if ((Test-Path -LiteralPath $buildRoot) -and
        -not (Test-Path -LiteralPath $buildRoot -PathType Container)) {
        throw "Expected a build directory at '$buildRoot'."
    }

    Invoke-CheckedNativeCommand -FilePath $cmakePath -Description 'CMake configure' -ArgumentList @(
        '-S', $repositoryRoot,
        '-B', $buildRoot,
        '-A', 'x64',
        "-DAIFRIENDS_DOTNET_EXECUTABLE=$dotnetPath"
    )

    Invoke-CheckedNativeCommand -FilePath $cmakePath -Description 'Release build' -ArgumentList @(
        '--build', $buildRoot,
        '--config', 'Release',
        '--target', 'AIFriendsCharacterHost', 'AIFriendsControlCenter',
        'AIFriendsNextSetupStub', 'AIFriendsNextUninstaller', 'AIFriendsNextPackager'
    )

    Remove-KnownBuildDirectory -RepositoryRoot $repositoryRoot -BuildRoot $buildRoot -TargetPath $stagingRoot -ExpectedPath $expectedStagingRoot

    Invoke-CheckedNativeCommand -FilePath $cmakePath -Description 'CMake install' -ArgumentList @(
        '--install', $buildRoot,
        '--config', 'Release',
        '--prefix', $stagingRoot
    )

    Test-InstallerStagingTree -RepositoryRoot $repositoryRoot -StagingRoot $stagingRoot

    $setupStubPath = Get-BuiltExecutablePath -RepositoryRoot $repositoryRoot -BuildRoot $buildRoot -TargetName 'AIFriendsNextSetupStub'
    $packagerPath = Get-BuiltExecutablePath -RepositoryRoot $repositoryRoot -BuildRoot $buildRoot -TargetName 'AIFriendsNextPackager'

    Write-Host "Setup stub: $setupStubPath"
    Write-Host "Native packager: $packagerPath"

    Initialize-KnownBuildDirectory -RepositoryRoot $repositoryRoot -BuildRoot $buildRoot -TargetPath $installerOutputDirectory -ExpectedPath $expectedInstallerOutputDirectory

    Remove-KnownBuildFile -RepositoryRoot $repositoryRoot -BuildRoot $buildRoot -TargetPath $installerPath -ExpectedPath (Join-Path $expectedInstallerOutputDirectory $installerFileName)

    Invoke-CheckedNativeCommand -FilePath $packagerPath -Description 'Native installer packaging' -ArgumentList @(
        '--stub', $setupStubPath,
        '--payload', $stagingRoot,
        '--output', $installerPath,
        '--version', $productVersion
    )

    if (-not (Test-Path -LiteralPath $installerPath -PathType Leaf)) {
        throw "Native packager reported success, but the expected installer was not created: '$installerPath'."
    }

    $installerLength = (Get-Item -LiteralPath $installerPath).Length
    $stubLength = (Get-Item -LiteralPath $setupStubPath).Length
    if ($installerLength -le $stubLength) {
        throw "Native packager did not append a payload to '$installerPath'."
    }

    Write-Host ''
    Write-Host "Installer created: $installerPath"
}

try {
    Invoke-InstallerBuild
} catch {
    [Console]::Error.WriteLine("ERROR: $($_.Exception.Message)")
    exit 1
}
