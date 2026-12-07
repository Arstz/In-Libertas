[CmdletBinding()]
param(
    [ValidateSet('Debug', 'Release')]
    [string] $Configuration = 'Release',
    [ValidateSet('All', 'MelonLoader', 'BepInEx')]
    [string] $Loader = 'All'
)

$ErrorActionPreference = 'Stop'

$projectRoot = Split-Path -Parent $PSScriptRoot
$buildDirectory = Join-Path $projectRoot 'build'
$workDirectory = Join-Path $projectRoot 'build-work'
$cmakeBuildDirectory = Join-Path $workDirectory 'cmake'
$editorBuildRoot = Join-Path $cmakeBuildDirectory 'editor'
$editorBuildDirectory = Join-Path $editorBuildRoot $Configuration
$editorOutputDirectory = Join-Path $buildDirectory 'In Libertas'
$hookOutputRoot = Join-Path $buildDirectory 'Hook'
$managedBuildRoot = Join-Path $workDirectory 'managed'
$hookRuntimeDirectory = Join-Path $cmakeBuildDirectory "hook-runtime\$Configuration"
$nativeBridgeBuildDirectory = Join-Path $workDirectory "native\$Configuration"
$hookLoaders = if ($Loader -eq 'All') { 'BepInEx', 'MelonLoader' } else { $Loader }
$hookProject = Join-Path $projectRoot 'src\hook\InFalsusCustomSongHook.csproj'
$nativeBridgeSource = Join-Path $projectRoot 'src\hook\native_jacket_resolver_bridge\native_jacket_resolver_bridge.cpp'
$nativeBridgeObject = Join-Path $nativeBridgeBuildDirectory 'native_jacket_resolver_bridge.obj'
$nativeBridgePdb = Join-Path $nativeBridgeBuildDirectory 'native_jacket_resolver_bridge.pdb'
$nativeBridgeLinkPdb = Join-Path $nativeBridgeBuildDirectory 'InFalsusNativeJacketResolverBridge.pdb'
$nativeBridgeImportLibrary = Join-Path $nativeBridgeBuildDirectory 'InFalsusNativeJacketResolverBridge.lib'
$nativeBridgeOutput = Join-Path $nativeBridgeBuildDirectory 'InFalsusNativeJacketResolverBridge.dll'
$vcpkgRoot = 'C:\vcpkg\vcpkg'
$toolchainFile = Join-Path $vcpkgRoot 'scripts\buildsystems\vcpkg.cmake'
$vswherePath = 'C:\Program Files (x86)\Microsoft Visual Studio\Installer\vswhere.exe'
$cmakePath = (Get-Command cmake -ErrorAction Stop).Source

if (-not (Test-Path -LiteralPath $toolchainFile -PathType Leaf)) {
    throw "vcpkg toolchain file not found: $toolchainFile"
}

if (-not (Test-Path -LiteralPath $vswherePath -PathType Leaf)) {
    throw "Visual Studio locator not found: $vswherePath"
}

$visualStudioRoot = & $vswherePath -latest -products '*' -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
$developerCommand = Join-Path $visualStudioRoot 'Common7\Tools\VsDevCmd.bat'
if (-not $visualStudioRoot -or -not (Test-Path -LiteralPath $developerCommand -PathType Leaf)) {
    throw 'Visual Studio with the C++ x64 toolset was not found.'
}

function Invoke-VisualStudioCommand {
    param([string] $Command)

    $batchCommand = 'call "' + $developerCommand + '" -arch=x64 -host_arch=x64 >nul && ' + $Command
    $startInfo = [System.Diagnostics.ProcessStartInfo]::new()
    $sourceEnvironment = [Environment]::GetEnvironmentVariables()
    $seenEnvironmentNames = [System.Collections.Generic.HashSet[string]]::new([System.StringComparer]::OrdinalIgnoreCase)

    $startInfo.FileName = $env:ComSpec
    $startInfo.Arguments = '/d /c ' + $batchCommand
    $startInfo.UseShellExecute = $false
    $processEnvironment = $startInfo.EnvironmentVariables
    if ($null -eq $processEnvironment) {
        $processEnvironment = $startInfo.EnvironmentVariables
    }
    $processEnvironment.Clear()
    foreach ($environmentName in $sourceEnvironment.Keys) {
        if (-not $seenEnvironmentNames.Add([string]$environmentName)) {
            continue
        }
        if ([string]$environmentName -ieq 'Path') {
            $processEnvironment['PATH'] = [string]$sourceEnvironment['Path']
        } else {
            $processEnvironment[[string]$environmentName] = [string]$sourceEnvironment[$environmentName]
        }
    }
    $processEnvironment['MSBUILDDISABLENODEREUSE'] = '1'

    $process = [System.Diagnostics.Process]::Start($startInfo)
    $process.WaitForExit()
    if ($process.ExitCode -ne 0) {
        throw "Visual Studio command failed: $Command"
    }
}

$configureCommand = "`"$cmakePath`" -S `"$projectRoot`" -B `"$cmakeBuildDirectory`" -G `"Visual Studio 17 2022`" -A x64 -DCMAKE_TOOLCHAIN_FILE=`"$toolchainFile`" -DCMAKE_RUNTIME_OUTPUT_DIRECTORY=`"$editorBuildRoot`" -DBUILD_TESTING=OFF"
$buildCommand = "`"$cmakePath`" --build `"$cmakeBuildDirectory`" --config $Configuration --target InLibertas InLibertasHookRuntime --parallel"
$nativeBridgeOptimization = if ($Configuration -eq 'Debug') { '/Od /Zi' } else { '/O2' }
$nativeBridgeCommand = "cl.exe /nologo /std:c++20 /EHsc /LD /MD $nativeBridgeOptimization /Fo`"$nativeBridgeObject`" /Fd`"$nativeBridgePdb`" /Fe`"$nativeBridgeOutput`" `"$nativeBridgeSource`" /link /IMPLIB:`"$nativeBridgeImportLibrary`" /PDB:`"$nativeBridgeLinkPdb`""

Invoke-VisualStudioCommand $configureCommand
Invoke-VisualStudioCommand $buildCommand
New-Item -ItemType Directory -Force -Path $nativeBridgeBuildDirectory | Out-Null
Invoke-VisualStudioCommand $nativeBridgeCommand

$hookAssemblies = @{}
foreach ($hookLoader in $hookLoaders) {
    $hookBuildDirectory = Join-Path $managedBuildRoot "$hookLoader\$Configuration"
    $hookIntermediateDirectory = Join-Path $managedBuildRoot "$hookLoader\obj"
    & dotnet build $hookProject --configuration $Configuration --output $hookBuildDirectory "-p:Loader=$hookLoader" `
        "-p:BaseIntermediateOutputPath=$hookIntermediateDirectory/" --nologo
    if ($LASTEXITCODE -ne 0) {
        throw "$hookLoader hook build failed with exit code $LASTEXITCODE."
    }
    $hookAssemblies[$hookLoader] = Join-Path $hookBuildDirectory 'InFalsusCustomSongHook.dll'
}

New-Item -ItemType Directory -Force -Path $editorOutputDirectory | Out-Null
Copy-Item -LiteralPath (Join-Path $editorBuildDirectory 'In Libertas.exe') -Destination $editorOutputDirectory -Force
Get-ChildItem -LiteralPath $editorBuildDirectory -File -Filter '*.dll' |
    Copy-Item -Destination $editorOutputDirectory -Force
Get-ChildItem -LiteralPath $editorBuildDirectory -Directory |
    Copy-Item -Destination $editorOutputDirectory -Recurse -Force

$hookRuntimeFiles = @(Get-ChildItem -LiteralPath $hookRuntimeDirectory -File -Filter '*.dll' |
    Select-Object -ExpandProperty FullName)
foreach ($hookLoader in $hookLoaders) {
    $hookOutputDirectory = Join-Path $hookOutputRoot $hookLoader
    New-Item -ItemType Directory -Force -Path $hookOutputDirectory | Out-Null
    Copy-Item -LiteralPath ($hookRuntimeFiles + $nativeBridgeOutput + $hookAssemblies[$hookLoader]) `
        -Destination $hookOutputDirectory -Force
}
