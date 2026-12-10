param([string]$Configuration = "Release", [switch]$KeepArtifacts)

$ErrorActionPreference = "Stop"

function Invoke-Native {
    param([string]$Program, [string[]]$Arguments)
    & $Program @Arguments
    if ($LASTEXITCODE -ne 0) { throw "$Program failed with exit code $LASTEXITCODE" }
}

$repository_root = Split-Path -Parent $PSScriptRoot
$build_root = Join-Path $repository_root "build"
$test_root = Join-Path $build_root "editor_pipeline_test"
$assets_root = Join-Path $test_root "project_assets"
$cmake_root = Join-Path $test_root "cmake"
$editor_cli = Join-Path $build_root "bin\$Configuration\editor_pipeline_cli.exe"
$pack_cli = Join-Path $build_root "bin\$Configuration\pack_cli.exe"

$resolved_build = [System.IO.Path]::GetFullPath($build_root)
$resolved_test = [System.IO.Path]::GetFullPath($test_root)
if (-not $resolved_test.StartsWith($resolved_build + [System.IO.Path]::DirectorySeparatorChar,
        [System.StringComparison]::OrdinalIgnoreCase)) {
    throw "Refusing to use an editor pipeline test directory outside build: $resolved_test"
}

Invoke-Native cmake @("--build", $build_root, "--config", $Configuration,
    "--target", "editor_pipeline_cli", "pack_cli")
if (Test-Path -LiteralPath $test_root) { Remove-Item -LiteralPath $test_root -Recurse -Force }
New-Item -ItemType Directory -Force -Path $assets_root, $cmake_root | Out-Null
Copy-Item -Path (Join-Path $repository_root "Salute\project_assets\*") -Destination $assets_root
$pipeline_shader = @'
#version 330 core
in vec2 uv;
out vec4 fragColor;
uniform sampler2D iChannel0;
void main() { fragColor = texture(iChannel0, uv); }
'@
Set-Content -LiteralPath (Join-Path $assets_root "image.glsl") -Value $pipeline_shader -Encoding Ascii
Set-Content -LiteralPath (Join-Path $assets_root "buffer_a.glsl") -Value $pipeline_shader -Encoding Ascii

$saved_project = Join-Path $test_root "project.json"
$exported_cues = Join-Path $test_root "cues.txt"
Invoke-Native $editor_cli @(
    (Join-Path $repository_root "Salute\project.json"),
    $saved_project,
    $exported_cues
)
$saved_json = Get-Content -LiteralPath $saved_project -Raw
$exported_text = Get-Content -LiteralPath $exported_cues -Raw
if ($saved_json -notmatch '"rendering_precision"\s*:\s*0') {
    throw "Legacy project did not save with backward-compatible LDR precision"
}
if ($exported_text -notmatch '(?m)^rendering_precision=0\r?$') {
    throw "LDR rendering precision was not exported"
}
if ($saved_json -notmatch '"final_tone_mapping"\s*:\s*0') {
    throw "Legacy project did not default final tone mapping to None"
}
if ($exported_text -notmatch '(?m)^final_tone_mapping=0\r?$') {
    throw "Default final tone mapping was not exported"
}

$hdr_input = Join-Path $test_root "hdr_input.json"
$hdr_saved = Join-Path $test_root "hdr_saved.json"
$hdr_cues = Join-Path $test_root "hdr_cues.txt"
$hdr_json = $saved_json -replace '"rendering_precision"\s*:\s*0', '"rendering_precision": 1'
$hdr_json = $hdr_json -replace '"final_tone_mapping"\s*:\s*0', '"final_tone_mapping": 2'
Set-Content -LiteralPath $hdr_input -Value $hdr_json -Encoding Ascii
Invoke-Native $editor_cli @($hdr_input, $hdr_saved, $hdr_cues)
if ((Get-Content -LiteralPath $hdr_saved -Raw) -notmatch '"rendering_precision"\s*:\s*1') {
    throw "HDR rendering precision did not survive project save/load"
}
if ((Get-Content -LiteralPath $hdr_cues -Raw) -notmatch '(?m)^rendering_precision=1\r?$') {
    throw "HDR rendering precision did not survive cues.txt export/import"
}
if ((Get-Content -LiteralPath $hdr_saved -Raw) -notmatch '"final_tone_mapping"\s*:\s*2') {
    throw "ACES final tone mapping did not survive project save/load"
}
if ((Get-Content -LiteralPath $hdr_cues -Raw) -notmatch '(?m)^final_tone_mapping=2\r?$') {
    throw "ACES final tone mapping did not survive cues.txt export/import"
}
$hdr_packed_cues = Join-Path $test_root "hdr_packed_cues.txt"
$hdr_packed_text = $exported_text -replace '(?m)^rendering_precision=0\r?$', 'rendering_precision=1'
$hdr_packed_text = $hdr_packed_text -replace '(?m)^final_tone_mapping=0\r?$', 'final_tone_mapping=2'
Set-Content -LiteralPath $hdr_packed_cues -Value $hdr_packed_text -Encoding Ascii
Invoke-Native $pack_cli @(
    $hdr_packed_cues,
    (Join-Path $cmake_root "packed_assets.h"),
    (Join-Path $test_root "pack_cache.txt"),
    $test_root
)
Invoke-Native cmake @("-S", $repository_root, "-B", $cmake_root)
Invoke-Native cmake @("--build", $cmake_root, "--config", $Configuration,
    "--target", "minimal_intro_packed")

$packed_executable = Join-Path $cmake_root "bin\$Configuration\minimal_intro_packed.exe"
if (-not (Test-Path -LiteralPath $packed_executable -PathType Leaf)) {
    throw "Packed runtime was not generated: $packed_executable"
}

Write-Host "[editor_pipeline_test] PASS"
Write-Host "  Project: $saved_project"
Write-Host "  Cues:    $exported_cues"
Write-Host "  Runtime: $packed_executable"
if (-not $KeepArtifacts) { Remove-Item -LiteralPath $test_root -Recurse -Force }
exit 0
