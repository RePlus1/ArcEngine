param(
    [string]$InnoCompiler,
    [switch]$SkipBuild,
    [switch]$Candidate
)
$ErrorActionPreference = 'Stop'
$repo = [IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..'))
$build = if ($env:ARC_BUILD_DIR) { [IO.Path]::GetFullPath($env:ARC_BUILD_DIR) } else { Join-Path $repo 'build/windows-vcpkg' }
$env:ARC_BUILD_DIR = $build
$env:PYTHONDONTWRITEBYTECODE = '1'
$env:ARC_RETAIN_TEST_FIXTURES = '1'
$env:QT_QPA_PLATFORM = 'windows'
if (!(Test-Path -LiteralPath $env:TEMP)) { throw 'The existing TEMP directory is required' }
if (!$InnoCompiler) { $InnoCompiler = Join-Path $repo 'build/tools/inno-setup/compiler/ISCC.exe' }
$InnoCompiler = [IO.Path]::GetFullPath($InnoCompiler)
if (!(Test-Path -LiteralPath $InnoCompiler)) {
    throw 'Provide an existing Inno Setup compiler. This script never downloads or installs tools.'
}
$cache = Get-Content -LiteralPath (Join-Path $build 'CMakeCache.txt')
function CacheValue([string]$name) {
    $line = $cache | Where-Object { $_ -match ('^' + [regex]::Escape($name) + ':') } | Select-Object -First 1
    if (!$line) { throw "CMake cache value missing: $name" }
    return $line.Substring($line.IndexOf('=') + 1)
}
$cmake = CacheValue 'CMAKE_COMMAND'
if (!$SkipBuild) {
    & $cmake --build $build --config Release --target ArcEditor ArcPlayer ArcExportTool ArcTests
    if ($LASTEXITCODE) { throw 'Release build failed' }
    & python -B (Join-Path $repo 'tests/batch.py') --task BE-029 --build $build --config Release --require lua.xml tests/run_lua_contract.py
    if ($LASTEXITCODE) { throw 'Release contract tests failed' }
}
$stamp = Get-Date -Format 'yyyyMMdd-HHmmss'
$packageRoot = Join-Path $build ('packages/ArcEditor-' + $stamp + '-' + [guid]::NewGuid().ToString('N').Substring(0, 6))
$payload = Join-Path $packageRoot 'payload'
$stageArguments=@((Join-Path $repo 'packaging/windows/stage_editor.py'),'--repo',$repo,'--destination',$payload)
if($Candidate){$stageArguments+='--candidate'}
$result = & python -B @stageArguments
if ($LASTEXITCODE -ne 0) { throw "Payload staging failed: $result" }
$staged = $result | ConvertFrom-Json
& $InnoCompiler ('/DPayloadDir=' + $payload) ('/DOutputDir=' + $packageRoot) ('/DAppVersion=' + $staged.version) (Join-Path $repo 'packaging/windows/ArcEditor.iss')
if ($LASTEXITCODE -ne 0) { throw 'Installer compilation failed' }
$installer = Join-Path $packageRoot ('ArcEditor-' + $staged.version + '-windows-x64-setup.exe')
@"
ArcEditor $($staged.version) Windows x64 installer

Run $(Split-Path $installer -Leaf) directly to open the installation wizard.
Default installation directory: the current user's LocalAppData\Programs\ArcEditor (changeable in Setup).
Installer temporary extraction uses the Windows TEMP/TMP environment.
After installation, launch ArcEditor.lnk in that directory.
Start menu shortcuts are optional and disabled by default.
The installer supports Simplified Chinese and English and includes an uninstaller.
It is not code-signed. No private project data, API keys or tests are included.
"@ | Set-Content -LiteralPath (Join-Path $packageRoot 'INSTALL.txt') -Encoding utf8
$hash = (Get-FileHash -LiteralPath $installer -Algorithm SHA256).Hash
($hash + '  ' + (Split-Path $installer -Leaf)) | Set-Content -LiteralPath ($installer + '.sha256') -Encoding ascii
$bundle = Join-Path $packageRoot ('ArcEditor-' + $staged.version + '-windows-x64-installer.zip')
Compress-Archive -LiteralPath @($installer, (Join-Path $packageRoot 'INSTALL.txt'), ($installer + '.sha256')) -DestinationPath $bundle
$result = [ordered]@{installer=$installer;bundle=$bundle;payload=$payload;files=$staged.files;payloadBytes=$staged.bytes;installerBytes=(Get-Item -LiteralPath $installer).Length;sha256=$hash;candidate=[bool]$Candidate;releasePublished=$false}
$result | ConvertTo-Json | Set-Content -LiteralPath (Join-Path $packageRoot 'package-result.json') -Encoding utf8
Write-Output ($result | ConvertTo-Json)
