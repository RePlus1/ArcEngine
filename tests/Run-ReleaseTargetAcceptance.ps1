param(
    [string]$Installer,
    [ValidatePattern('^[A-Fa-f0-9]{64}$')][string]$ExpectedSha256,
    [string]$WorkRoot=(Join-Path ([Environment]::GetFolderPath('LocalApplicationData')) 'ArcEngineAcceptance'),
    [switch]$PreflightOnly,
    [string]$ResumeResult,
    [ValidatePattern('^[A-Fa-f0-9]{64}$')][string]$ExpectedManifestSha256,
    [ValidatePattern('^\d+\.\d+\.\d+$')][string]$ExpectedVersion='1.0.0'
)
# Standalone Windows PowerShell 5.1 script. No Python, VS, CMake or vcpkg required.
$ErrorActionPreference='Stop'
$previous=$null
if($ResumeResult) {
    $ResumeResult=[IO.Path]::GetFullPath($ResumeResult.Trim().Trim('"'))
    $previous=Get-Content -LiteralPath $ResumeResult -Raw | ConvertFrom-Json
    if(!$PSBoundParameters.ContainsKey('ExpectedVersion') -and $previous.engineVersion -match '^\d+\.\d+\.\d+$'){
        $ExpectedVersion=$previous.engineVersion
    }
    if(!$previous.installedFilesVerified -or $previous.uninstallPassed){throw 'Resume requires a verified installation that has not been uninstalled'}
    if(!$Installer){$Installer=$previous.installer}
    if(!$ExpectedSha256 -or !$ExpectedManifestSha256){throw 'Resume requires trusted installer and package-manifest SHA-256 values'}
    if($previous.installerSha256 -ne $ExpectedSha256){throw 'Original installer identity differs from the trusted candidate'}
    $WorkRoot=Split-Path -Parent ([IO.Path]::GetFullPath($previous.runRoot))
}
if(!$Installer -or !$ExpectedSha256){throw 'Installer and ExpectedSha256 are required for a new run'}
$Installer=[IO.Path]::GetFullPath($Installer)
$WorkRoot=[IO.Path]::GetFullPath($WorkRoot)
foreach($candidatePath in @($Installer,$WorkRoot)) {
    $ancestor=$candidatePath
    while($ancestor) {
        if(Test-Path -LiteralPath $ancestor) {
            if((Get-Item -LiteralPath $ancestor -Force).Attributes -band [IO.FileAttributes]::ReparsePoint){throw "Reparse-point path rejected: $ancestor"}
        }
        $parent=[IO.Path]::GetDirectoryName($ancestor)
        if($parent -eq $ancestor){break};$ancestor=$parent
    }
}
if(!(Test-Path -LiteralPath $Installer -PathType Leaf)){throw 'Installer missing'}
if((Get-FileHash -LiteralPath $Installer -Algorithm SHA256).Hash -ne $ExpectedSha256){throw 'Installer SHA-256 mismatch; nothing installed'}
if(![Environment]::Is64BitProcess){throw 'Run the 64-bit Windows PowerShell'}
$attempt=(Get-Date -Format 'yyyyMMdd-HHmmss')+'-'+[guid]::NewGuid().ToString('N').Substring(0,8)
$runRoot=if($previous){[IO.Path]::GetFullPath($previous.runRoot)}else{Join-Path $WorkRoot $attempt}
$install=Join-Path $runRoot 'Installed'
if($previous) {
    if([IO.Path]::GetFullPath($previous.installation) -ne $install){throw 'Original installation must be the exact Installed child of its run root'}
    foreach($path in @($runRoot,$install)) {
        if(!(Test-Path -LiteralPath $path -PathType Container) -or ((Get-Item -LiteralPath $path -Force).Attributes -band [IO.FileAttributes]::ReparsePoint)){throw 'Resume directory missing or redirected'}
    }
    if(@(Get-ChildItem -LiteralPath $install -Recurse -Force | Where-Object {$_.Attributes -band [IO.FileAttributes]::ReparsePoint}).Count){throw 'Resume installation contains redirected paths'}
    if((Get-FileHash -LiteralPath (Join-Path $install 'package-manifest.json')).Hash -ne $ExpectedManifestSha256){throw 'Installed package manifest differs from the trusted candidate'}
    $windowsNow=Get-ItemProperty 'HKLM:\SOFTWARE\Microsoft\Windows NT\CurrentVersion'
    if($previous.machine.computer -ne $env:COMPUTERNAME -or [int]$previous.machine.build -ne [int]$windowsNow.CurrentBuildNumber -or $previous.machine.architecture -ne $env:PROCESSOR_ARCHITECTURE){throw 'Resume must run on the original machine and OS build'}
}
if($PreflightOnly){@{installer=$Installer;workRoot=$WorkRoot;resume=[bool]$previous;preflightOnly=$true;filesWritten=$false}|ConvertTo-Json;exit 0}
$projects=Join-Path $runRoot 'Projects'
$resultPath=Join-Path $runRoot $(if($previous){'target-results-resumed-'+$attempt+'.json'}else{'target-results.json'})
$oldTemp=$env:TEMP;$oldTmp=$env:TMP;$oldPath=$env:PATH
if(!$previous){New-Item -ItemType Directory -Path (Join-Path $runRoot 'tmp'),$projects | Out-Null}
$env:TEMP=Join-Path $runRoot 'tmp';$env:TMP=$env:TEMP
$record=[ordered]@{passed=$false;status='running';runRoot=$runRoot;installation=$install;installer=$Installer;installerSha256=$ExpectedSha256;cleanMachineDeclared=$false;manualEditorPassed=$false;uninstallConfirmed=$false;uninstallPassed=$false;directoriesAutomaticallyCleaned=@();errors=@()}
if($previous) {
    $record.cleanMachineDeclared=$previous.cleanMachineDeclared
    $record.previousAttempt=@{report=$ResumeResult;sha256=(Get-FileHash -LiteralPath $ResumeResult).Hash;status=$previous.status;errors=@($previous.errors)}
    $record.resumedWithoutReinstall=$true
    if($previous.testFixture){$record.testFixture=$true}
}
function SaveReport {
    $record.updatedUtc=[DateTime]::UtcNow.ToString('o')
    $record | ConvertTo-Json -Depth 12 | Set-Content -LiteralPath $resultPath -Encoding UTF8
}
function RunChecked([string]$exe,[string[]]$arguments,[string]$label,[int]$timeout=60000) {
    $child=Start-Process -FilePath $exe -ArgumentList $arguments -WorkingDirectory $runRoot -WindowStyle Hidden -PassThru
    if(!$child.WaitForExit($timeout)){Stop-Process -Id $child.Id;throw "$label timed out; all fixtures retained"}
    $child.WaitForExit()
    if($child.ExitCode -ne 0){throw "$label failed: exit $($child.ExitCode)"}
}
try {
    $windows=Get-ItemProperty 'HKLM:\SOFTWARE\Microsoft\Windows NT\CurrentVersion'
    $build=[int]$windows.CurrentBuildNumber
    $record.machine=@{build=$build;displayVersion=$windows.DisplayVersion;architecture=$env:PROCESSOR_ARCHITECTURE;computer=$env:COMPUTERNAME;frozenTargetBuild=22631}
    $record.matchesFrozenTarget=($build -eq 22631)
    $record.developerCommandsFound=@('cl.exe','cmake.exe','ninja.exe','vcpkg.exe' | Where-Object {Get-Command $_ -ErrorAction SilentlyContinue})
    Write-Host "Required target: clean Windows 11 x64 build 22631. Observed build: $build."
    if(!$previous){$record.cleanMachineDeclared=((Read-Host 'Is this an independent clean target without developer tools? Type CLEAN to confirm').Trim() -ieq 'CLEAN')}
    if(!$record.cleanMachineDeclared){throw 'Clean target not confirmed; no installation performed'}
    if(!$previous) {
    foreach($key in @('HKCU:\Software\Microsoft\Windows\CurrentVersion\Uninstall\{E894FC1D-24E1-48AB-B312-178731CF8BD7}_is1','HKLM:\Software\Microsoft\Windows\CurrentVersion\Uninstall\{E894FC1D-24E1-48AB-B312-178731CF8BD7}_is1')) {
        if(Test-Path -LiteralPath $key){throw 'An ArcEditor installation is already registered; use a clean target instead of replacing it'}
    }
    SaveReport
    RunChecked $Installer @('/VERYSILENT','/SUPPRESSMSGBOXES','/NORESTART','/SP-','/NOICONS','/TASKS=""',('/DIR="'+$install+'"'),('/LOG="'+(Join-Path $runRoot 'install.log')+'"')) 'Install'
    }
    $manifest=Get-Content -LiteralPath (Join-Path $install 'package-manifest.json') -Raw | ConvertFrom-Json
    if($manifest.engineVersion -ne $ExpectedVersion){throw "Expected the $ExpectedVersion candidate payload"}
    foreach($file in $manifest.files) {
        $path=[IO.Path]::GetFullPath((Join-Path $install $file.path))
        if(!$path.StartsWith($install+'\',[StringComparison]::OrdinalIgnoreCase)){throw 'Unsafe package manifest path'}
        if(!(Test-Path -LiteralPath $path -PathType Leaf) -or (Get-FileHash -LiteralPath $path).Hash -ne $file.sha256){throw "Installed file mismatch: $($file.path)"}
    }
    $record.installedFilesVerified=$manifest.files.Count
    $record.engineVersion=$manifest.engineVersion
    $runtime=Join-Path $install 'Release'
    $source=Join-Path $install 'examples/SampleGame'
    $project=Join-Path $projects 'KeyEscape'
    if(!$previous) {
    New-Item -ItemType Directory -Path (Join-Path $project 'Settings') | Out-Null
    Copy-Item -LiteralPath (Join-Path $source 'Assets') -Destination $project -Recurse
    Copy-Item -LiteralPath (Join-Path $source 'Settings/Input.json') -Destination (Join-Path $project 'Settings/Input.json')
    Copy-Item -LiteralPath (Join-Path $source 'KeyEscape.arcproj') -Destination $project
    }
    $projectFile=Join-Path $project 'KeyEscape.arcproj'
    if(!(Test-Path -LiteralPath $projectFile)){throw 'Existing Key Escape project missing; no original project is replaced'}
    $env:PATH="$env:SystemRoot\System32;$env:SystemRoot"
    $editor=$null
    if(!$previous){$editor=Start-Process -FilePath (Join-Path $runtime 'ArcEditor.exe') -ArgumentList @('--project',('"'+$projectFile+'"')) -WorkingDirectory $projects -WindowStyle Normal -PassThru}
    else{Write-Host 'Resuming verified installation without reinstalling. Confirm your earlier editor checks below; repeat them manually if needed.'}
    Write-Host 'In the editor: create a separate writable project from a template; edit, save, close/reopen, Play/Stop, Undo/Redo; inspect Problems/Console.'
    Write-Host 'Also open the AI Assistant for the first time, close/reopen it, open AI settings from Settings, and close the editor normally. Check Inspector Transform/Camera/Sprite and Character Controller fields at narrow/wide panel sizes; text and multi-row controls must remain readable.'
    Write-Host 'Open the logic graph editor, create/connect/move nodes, save and close/reopen it; confirm there is no runtime assertion or crash. Do not count Ignore on an error dialog as a pass.'
    Write-Host 'Verify title-bar blank-area drag in restored/maximized states (including drag-to-restore), double-click maximize/restore, and edge/corner resizing; menu, playback and window buttons must remain clickable.'
    $record.manualChecklistVersion=4
    Write-Host "Keep all new projects below $projects. Do not store your project inside $install."
    $record.manualEditorPassed=((Read-Host 'Close the editor after all checks. Type PASS if every check passed').Trim() -ieq 'PASS')
    if($editor -and !$editor.HasExited){throw 'Editor is still running; close it before resuming'}
    if(@(Get-Process ArcEditor -ErrorAction SilentlyContinue | Where-Object {$_.Path -eq (Join-Path $runtime 'ArcEditor.exe')}).Count){throw 'Candidate editor is still running; close it before resuming'}
    if(!$record.manualEditorPassed){throw 'Manual editor acceptance did not pass'}
    $game=Join-Path $runRoot 'ExportedGame'
    if(Test-Path -LiteralPath $game){$game=Join-Path $runRoot ('ExportedGame-'+$attempt)}
    RunChecked (Join-Path $runtime 'ArcExportTool.exe') @('--project',('"'+$projectFile+'"'),'--runtime',('"'+$runtime+'"'),'--output',('"'+$game+'"')) 'Export'
    RunChecked (Join-Path $runtime 'ArcExportTool.exe') @('--verify',('"'+$game+'"')) 'Package audit'
    # Do not inherit developer profiling flags that would shorten the two-level smoke.
    $oldFrames=$env:ARC_BENCHMARK_FRAMES
    try {$env:ARC_BENCHMARK_FRAMES=$null;RunChecked (Join-Path $game 'ArcPlayer.exe') @('--smoke-test') 'Two-level Player' 55000}
    finally {$env:ARC_BENCHMARK_FRAMES=$oldFrames}
    RunChecked (Join-Path $runtime 'ArcExportTool.exe') @('--verify',('"'+$game+'"')) 'Post-run audit'
    $record.game=@{directory=$game;playerExitCode=0;systemPathOnly=$true;verifiedAfterRun=$true;log=(Join-Path $game 'Logs/Player.log')}
    SaveReport
    $resolvedInstall=[IO.Path]::GetFullPath($install)
    if(!$resolvedInstall.StartsWith($runRoot+'\',[StringComparison]::OrdinalIgnoreCase)){throw 'Uninstall path escaped this validation root'}
    if(@(Get-ChildItem -LiteralPath $resolvedInstall -Recurse -Force | Where-Object {$_.Attributes -band [IO.FileAttributes]::ReparsePoint}).Count){throw 'Reparse-point found inside installation; uninstall not attempted'}
    $bytes=[long](Get-ChildItem -LiteralPath $resolvedInstall -File -Recurse | Measure-Object -Property Length -Sum).Sum
    Write-Host "Uninstall deletion target: $resolvedInstall"
    Write-Host 'Purpose: this validation installation only; Projects, ExportedGame, logs and target-results.json are outside it and will be retained.'
    Write-Host "Estimated reclaimable file bytes: $bytes. No cache/project cleanup will run."
    $record.uninstallPlan=@{path=$resolvedInstall;purpose='Validation application installation only';estimatedBytes=$bytes}
    SaveReport
    $record.uninstallConfirmed=((Read-Host 'Type UNINSTALL to authorize the exact deletion above; any other response skips it').Trim() -ieq 'UNINSTALL')
    if($record.uninstallConfirmed) {
        $uninstaller=Join-Path $resolvedInstall 'unins000.exe'
        RunChecked $uninstaller @('/VERYSILENT','/SUPPRESSMSGBOXES','/NORESTART',('/LOG="'+(Join-Path $runRoot ('uninstall-'+$attempt+'.log'))+'"')) 'Uninstall'
        $remaining=@($manifest.files | Where-Object {Test-Path -LiteralPath (Join-Path $resolvedInstall $_.path)})
        $record.uninstallPassed=($remaining.Count -eq 0)
        $record.uninstallPayloadFilesRemaining=$remaining.Count
        $record.uninstallRegistrationRemaining=(Test-Path 'HKCU:\Software\Microsoft\Windows\CurrentVersion\Uninstall\{E894FC1D-24E1-48AB-B312-178731CF8BD7}_is1')
        $record.uninstallPassed=$record.uninstallPassed -and !$record.uninstallRegistrationRemaining
        $record.retainedSettings=@(Get-ChildItem -LiteralPath $resolvedInstall -File -Recurse -ErrorAction SilentlyContinue | ForEach-Object {$_.FullName})
    }
    $record.workflowPassed=$record.manualEditorPassed -and $record.uninstallPassed -and $record.game.verifiedAfterRun
    $record.passed=$record.matchesFrozenTarget -and $record.cleanMachineDeclared -and $record.workflowPassed -and $record.developerCommandsFound.Count -eq 0
    $record.status=if($record.passed){'target acceptance passed; release approval and performance remain separate'}elseif($record.workflowPassed){'workflow passed on observed OS; frozen target environment remains pending'}else{'target acceptance incomplete; inspect fields'}
    Write-Host $record.status
} catch {
    $record.errors+=@($_.Exception.Message);$record.status='failed';Write-Warning $_.Exception.Message
} finally {
    SaveReport
    $env:TEMP=$oldTemp;$env:TMP=$oldTmp;$env:PATH=$oldPath
    Write-Host "Retained target report: $resultPath"
}
if($record.status -eq 'failed'){exit 1}
if(!$record.passed){exit 2}
