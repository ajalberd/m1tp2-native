param(
    [string]$GameDir = "",
    [string]$ZigExe  = "",
    [string]$TestLabel = "", # shown in the launcher and the log, for builds that are not a release
    [switch]$SimulatorOnly,
    [switch]$TestCampaign,
    [switch]$TestCampaignUI,
    [switch]$TestFoliage
)

$ErrorActionPreference = "Stop"

$repoRoot = Split-Path -Parent $MyInvocation.MyCommand.Path
$src      = Join-Path $repoRoot "src"
$build    = Join-Path $repoRoot "build"
$thirdPty = Join-Path $repoRoot "third_party"
$sdlVer   = "3.4.20"
$sdlDir   = Join-Path $thirdPty "SDL3-$sdlVer"
$sdlRoot  = Join-Path $sdlDir "i686-w64-mingw32"
$imguiVer = "1.91.8"
$imguiDir = Join-Path $thirdPty "imgui-$imguiVer"
$stbDir   = Join-Path $thirdPty "stb"

# Locate Zig compiler
if ([string]::IsNullOrWhiteSpace($ZigExe)) {
    if ($env:ZIG_EXE -and (Test-Path $env:ZIG_EXE)) {
        $ZigExe = $env:ZIG_EXE
    } elseif (Get-Command zig -ErrorAction SilentlyContinue) {
        $ZigExe = (Get-Command zig).Source
    } elseif (Test-Path (Join-Path $thirdPty "zig\zig-x86_64-windows-0.14.1\zig.exe")) {
        $ZigExe = Join-Path $thirdPty "zig\zig-x86_64-windows-0.14.1\zig.exe"
    } elseif (Test-Path "C:\tools\zig\zig-x86_64-windows-0.14.1\zig.exe") {
        $ZigExe = "C:\tools\zig\zig-x86_64-windows-0.14.1\zig.exe"
    } else {
        throw "Zig compiler not found! Install Zig 0.14+ and add it to PATH, or pass -ZigExe <path>."
    }
}

New-Item -ItemType Directory -Force -Path $thirdPty, $build, $stbDir | Out-Null

# No game, rendering libraries or asset downloads for strategic simulation.
if ($SimulatorOnly -or $TestCampaign) {
    & $ZigExe c++ -target x86-windows-gnu -O2 -std=c++20 -I"$src" "$repoRoot\tools\campaign_sim.cpp" -o "$build\campaign_sim.exe"
    if ($LASTEXITCODE) { throw "Campaign simulator build failed" }
    if ($SimulatorOnly) { Write-Host "Built $build\campaign_sim.exe"; return }
}

# Auto-download official SDL3 MinGW dev package if not present
if (-not (Test-Path (Join-Path $sdlRoot "lib\libSDL3.dll.a"))) {
    $zipPath = Join-Path $thirdPty "SDL3-devel-$sdlVer-mingw.zip"
    if (-not (Test-Path $zipPath)) {
        $url = "https://github.com/libsdl-org/SDL/releases/download/release-$sdlVer/SDL3-devel-$sdlVer-mingw.zip"
        Write-Host "Downloading SDL3 $sdlVer MinGW dev package..."
        Invoke-WebRequest -Uri $url -OutFile $zipPath -UseBasicParsing
    }
    Write-Host "Extracting SDL3 $sdlVer..."
    Expand-Archive -Path $zipPath -DestinationPath $thirdPty -Force
}

# Auto-download Dear ImGui if not present
if (-not (Test-Path (Join-Path $imguiDir "imgui.h"))) {
    $imguiZip = Join-Path $thirdPty "imgui-$imguiVer.zip"
    if (-not (Test-Path $imguiZip)) {
        $url = "https://github.com/ocornut/imgui/archive/refs/tags/v$imguiVer.zip"
        Write-Host "Downloading Dear ImGui v$imguiVer..."
        Invoke-WebRequest -Uri $url -OutFile $imguiZip -UseBasicParsing
    }
    Write-Host "Extracting Dear ImGui v$imguiVer..."
    Expand-Archive -Path $imguiZip -DestinationPath $thirdPty -Force
}

# Auto-download stb_image.h if not present
$stbH = Join-Path $stbDir "stb_image.h"
if (-not (Test-Path $stbH)) {
    Write-Host "Downloading stb_image.h..."
    Invoke-WebRequest -Uri "https://raw.githubusercontent.com/nothings/stb/master/stb_image.h" -OutFile $stbH -UseBasicParsing
}

@"
LIBRARY ddraw.dll
EXPORTS
    DirectDrawCreate=DirectDrawCreate@12
    DirectDrawEnumerateA=DirectDrawEnumerateA@8
"@ | Set-Content -Encoding ASCII (Join-Path $build "ddraw.def")

$imguiSources = @(
    "$imguiDir\imgui.cpp",
    "$imguiDir\imgui_draw.cpp",
    "$imguiDir\imgui_tables.cpp",
    "$imguiDir\imgui_widgets.cpp",
    "$imguiDir\backends\imgui_impl_sdl3.cpp",
    "$imguiDir\backends\imgui_impl_opengl3.cpp"
)

# Keep the original cutout art inside the DLL and the standalone renderer test.
# Escaped bytes keep paths, CWD and external file packaging out of the render path.
$atlas = [IO.File]::ReadAllBytes((Join-Path $repoRoot 'assets\foliage\woodland.png'))
$atlasHeader = Join-Path $build 'foliage_png.inc'
$encoded = '"' + '\x' + [BitConverter]::ToString($atlas).Replace('-', '\x') + '"'
if (!(Test-Path $atlasHeader) -or [IO.File]::ReadAllText($atlasHeader) -cne $encoded) {
    [IO.File]::WriteAllText($atlasHeader, $encoded)
}

$oilAtlas = [IO.File]::ReadAllBytes((Join-Path $repoRoot 'assets\oilfield\oilfield.png'))
$oilHeader = Join-Path $build 'oilfield_png.inc'
$oilEncoded = '"' + '\x' + [BitConverter]::ToString($oilAtlas).Replace('-', '\x') + '"'
if (!(Test-Path $oilHeader) -or [IO.File]::ReadAllText($oilHeader) -cne $oilEncoded) {
    [IO.File]::WriteAllText($oilHeader, $oilEncoded)
}

# Stamp git branch, short SHA, and dirty flag into build_info.h for launcher & DLL logs.
$gitSha = "unknown"
$gitBranch = "unknown"
$gitDirty = 0
if (Get-Command git -ErrorAction SilentlyContinue) {
    $shaOut = (& git -C $repoRoot rev-parse --short HEAD 2>$null)
    if ($LASTEXITCODE -eq 0 -and $shaOut) { $gitSha = "$shaOut".Trim() }
    $brOut = (& git -C $repoRoot rev-parse --abbrev-ref HEAD 2>$null)
    if ($LASTEXITCODE -eq 0 -and $brOut) { $gitBranch = "$brOut".Trim() }
    $stOut = (& git -C $repoRoot status --porcelain 2>$null)
    if ($LASTEXITCODE -eq 0 -and $stOut) { $gitDirty = 1 }
}
$dirtySuffix = if ($gitDirty -eq 1) { "-dirty" } else { "" }
$buildTag = "$gitBranch@$gitSha$dirtySuffix"
$buildInfoHeader = Join-Path $build 'build_info.h'
$buildInfoText = @"
#pragma once
#define M1TP2_BUILD_GIT_SHA "$gitSha$dirtySuffix"
#define M1TP2_BUILD_BRANCH  "$gitBranch"
#define M1TP2_BUILD_DIRTY   $gitDirty
#define M1TP2_BUILD_TAG     "$buildTag"
#define M1TP2_TEST_LABEL    "$TestLabel"
"@
if (!(Test-Path $buildInfoHeader) -or [IO.File]::ReadAllText($buildInfoHeader) -cne $buildInfoText) {
    [IO.File]::WriteAllText($buildInfoHeader, $buildInfoText)
}
Write-Host "Build stamp: $buildTag"

# Precompile Dear ImGui object files once (reused by both m1tp2_recomp.dll and m1tp2_native.exe)
$imguiObjs = @()
foreach ($s in $imguiSources) {
    $obj = Join-Path $build ([System.IO.Path]::GetFileNameWithoutExtension($s) + ".o")
    $imguiObjs += $obj
    if (-not (Test-Path $obj) -or (Get-Item $s).LastWriteTime -gt (Get-Item $obj).LastWriteTime) {
        Write-Host "Compiling $(Split-Path -Leaf $s)..."
        & $ZigExe c++ -target x86-windows-gnu -O2 -std=c++20 -c `
            -I"$sdlRoot\include" -I"$imguiDir" -I"$imguiDir\backends" `
            "$s" -o "$obj"
        if ($LASTEXITCODE -ne 0) { throw "Failed to compile $s" }
    }
}

Write-Host "Building m1tp2_recomp.dll (32-bit x86, SDL3 + OpenGL 3.3 + Dear ImGui)..."
& $ZigExe c++ -target x86-windows-gnu -O2 -std=c++20 -shared `
    -I"$sdlRoot\include" -I"$imguiDir" -I"$imguiDir\backends" -I"$stbDir" -I"$src" -I"$build" `
    "$src\core_main.cpp" `
    "$src\patch.cpp" `
    "$src\heap_guard.cpp" `
    "$src\vfs_mod.cpp" `
    "$src\campaign_hud.cpp" "$src\crew.cpp" "$src\tc_gun.cpp" "$src\action_cam.cpp" "$src\bailout.cpp" "$src\deployment.cpp" "$src\dynamic_campaign.cpp" "$src\campaign_worker.cpp" `
    "$src\campaign_director.cpp" "$src\campaign_tactics.cpp" `
    "$src\gunnery.cpp" `
    "$src\combat_ai.cpp" "$src\helicopter.cpp" "$src\gunship.cpp" "$src\threat.cpp" "$src\evasion.cpp" `
    "$src\hit_feedback.cpp" "$src\ricochet_sfx.cpp" "$src\realistic_sight.cpp" `
    "$src\audio_mixer.cpp" "$src\spatial_audio.cpp" "$src\crew_loss.cpp" "$src\map_outline.cpp" `
    "$src\joystick_sdl.cpp" `
    "$src\gl_loader.cpp" `
    "$src\overlay_ui.cpp" "$src\campaign_ui.cpp" "$src\campaign_map.cpp" `
    "$src\video_sdl.cpp" `
    "$src\forest_cover.cpp" `
    "$src\vehicle_driving.cpp" `
    "$src\world_dynamic.cpp" `
    "$src\foliage_3d.cpp" `
    "$src\foliage_mesh.cpp" `
    "$src\glide_gl.cpp" `
    "$src\diagnostics.cpp" `
    "$src\radio_chatter.cpp" "$src\proving_grounds.cpp" "$src\strongpoint.cpp" "$src\objectives.cpp" "$src\resupply.cpp" "$src\installations.cpp" "$src\vehicle_damage.cpp" `
    "$src\net_lan.cpp" "$src\campaign_coop.cpp" "$src\coop_field.cpp" `
    $imguiObjs `
    "$sdlRoot\lib\libSDL3.dll.a" -lopengl32 -luser32 -lkernel32 -lshell32 -lws2_32 -liphlpapi `
    -o "$build\m1tp2_recomp.dll"
if ($LASTEXITCODE -ne 0) { throw "Failed to build m1tp2_recomp.dll" }

Write-Host "Building zero-CRT native ddraw.dll bootstrap..."
& $ZigExe cc -target x86-windows-gnu -O2 -shared `
    "-Wl,-e,DllMain@12" `
    "$src\ddraw_shim.c" `
    "$build\ddraw.def" `
    -luser32 -lkernel32 `
    -o "$build\ddraw.dll"
if ($LASTEXITCODE -ne 0) { throw "Failed to build ddraw.dll" }

Write-Host "Building m1tp2_native.exe GUI Launcher (SDL3 + OpenGL 3.3 + Dear ImGui)..."
& $ZigExe c++ -target x86-windows-gnu -O2 -std=c++20 "-Wl,--subsystem,windows" `
    -I"$sdlRoot\include" -I"$imguiDir" -I"$imguiDir\backends" -I"$stbDir" -I"$src" -I"$build" `
    "$src\m1tp2_launcher.cpp" `
    $imguiObjs `
    "$sdlRoot\lib\libSDL3.dll.a" -lopengl32 -luser32 -lkernel32 -lshell32 -lwinhttp -lbcrypt -lws2_32 -liphlpapi `
    -o "$build\m1tp2_native.exe"
if ($LASTEXITCODE -ne 0) { throw "Failed to build m1tp2_native.exe" }

Copy-Item -Force "$sdlRoot\bin\SDL3.dll" "$build\SDL3.dll"

if ($TestCampaign) {
    & $ZigExe c++ -target x86-windows-gnu -O2 -UNDEBUG -std=c++20 `
        -I"$src" "$repoRoot\tests\campaign_test.cpp" -o "$build\campaign_test.exe"
    if ($LASTEXITCODE -ne 0) { throw "Campaign test compilation failed" }
    Push-Location -LiteralPath $build
    try {
        & "$build\campaign_test.exe"
        if ($LASTEXITCODE -ne 0) { throw "Campaign tests failed, skipping staging" }
        & "$build\campaign_sim.exe" --lodz --trace
        if ($LASTEXITCODE -ne 0) { throw "Lodz simulator regression failed" }
        & "$build\campaign_sim.exe" --orders "$repoRoot\tests\campaign_orders.txt" --seed 1
        if ($LASTEXITCODE -ne 0) { throw "Scripted campaign simulation failed" }
    } finally {
        Pop-Location
    }
}

if ($TestCampaignUI) {
    Write-Host "Testing campaign UI in a hidden OpenGL context..."
    & $ZigExe c++ -target x86-windows-gnu -O2 -UNDEBUG -std=c++20 `
        -I"$src" -I"$sdlRoot\include" -I"$imguiDir" -I"$imguiDir\backends" `
        "$repoRoot\tests\campaign_ui_test.cpp" "$src\campaign_ui.cpp" "$src\campaign_map.cpp" $imguiObjs `
        "$sdlRoot\lib\libSDL3.dll.a" -lopengl32 -lshell32 -o "$build\campaign_ui_test.exe"
    if ($LASTEXITCODE -ne 0) { throw "Campaign UI test compilation failed" }
    $world = if ($GameDir) { Join-Path $GameDir "World" } else { "World" }
    & "$build\campaign_ui_test.exe" $world
    if ($LASTEXITCODE -ne 0) { throw "Campaign UI tests failed, skipping staging" }
}

if ($TestFoliage) {
    Write-Host "Testing 3D foliage in a hidden OpenGL context..."
    & $ZigExe c++ -target x86-windows-gnu -O2 -UNDEBUG -std=c++20 `
        -I"$src" -I"$build" -I"$stbDir" -I"$sdlRoot\include" "$repoRoot\tests\foliage_test.cpp" `
        "$src\gl_loader.cpp" "$src\foliage_mesh.cpp" "$sdlRoot\lib\libSDL3.dll.a" `
        -lopengl32 -o "$build\foliage_test.exe"
    if ($LASTEXITCODE -ne 0) { throw "Foliage test compilation failed" }
    $testArgs = @()
    if ($GameDir) { $testArgs += (Resolve-Path -LiteralPath (Join-Path $GameDir "World")).Path }
    Push-Location -LiteralPath $build
    try {
        & "$build\foliage_test.exe" @testArgs
        if ($LASTEXITCODE -ne 0) { throw "Foliage tests failed, skipping staging" }
    } finally {
        Pop-Location
    }
}

# Stage into game root if -GameDir passed OR parent folder contains M1TP2.exe
if ([string]::IsNullOrWhiteSpace($GameDir)) {
    $parentDir = Split-Path -Parent $repoRoot
    if (Test-Path (Join-Path $parentDir "M1TP2.exe")) {
        $GameDir = $parentDir
    }
}

if (-not [string]::IsNullOrWhiteSpace($GameDir) -and (Test-Path $GameDir)) {
    Copy-Item -Force "$build\m1tp2_recomp.dll" (Join-Path $GameDir "m1tp2_recomp.dll")
    Copy-Item -Force "$build\ddraw.dll"        (Join-Path $GameDir "ddraw.dll")
    Copy-Item -Force "$build\m1tp2_native.exe" (Join-Path $GameDir "m1tp2_native.exe")
    Copy-Item -Force "$build\SDL3.dll"         (Join-Path $GameDir "SDL3.dll")
    $keysSrc = Join-Path $repoRoot "docs\M1TP2_Quickstart_Keys.png"
    if (Test-Path $keysSrc) {
        $docsDst = Join-Path $GameDir "docs"
        New-Item -ItemType Directory -Force -Path $docsDst | Out-Null
        Copy-Item -Force $keysSrc (Join-Path $docsDst "M1TP2_Quickstart_Keys.png")
    }
    $voiceDst = Join-Path $GameDir "Sound\tc_spotter"
    New-Item -ItemType Directory -Force -Path $voiceDst | Out-Null
    Copy-Item -Path (Join-Path $repoRoot "assets\voice\*.wav") -Destination $voiceDst -Force
    $hitDst = Join-Path $GameDir "Sound\armor_hits"
    New-Item -ItemType Directory -Force -Path $hitDst | Out-Null
    Copy-Item -Path (Join-Path $repoRoot "assets\armor_hits\*.wav") -Destination $hitDst -Force
    $foliageSrc = Join-Path $repoRoot "assets\foliage"
    if (Test-Path -LiteralPath $foliageSrc) {
        $foliageDst = Join-Path $GameDir "foliage"
        New-Item -ItemType Directory -Force -Path $foliageDst | Out-Null
        Get-ChildItem -LiteralPath $foliageSrc -File | Where-Object { $_.Extension -in '.obj', '.mtl' } |
            Copy-Item -Destination $foliageDst -Force
    }
    Write-Host "Staged binaries & quickstart docs to: $GameDir"
}

Write-Host "Build succeeded!"
Get-Item "$build\ddraw.dll", "$build\m1tp2_recomp.dll", "$build\m1tp2_native.exe", "$build\SDL3.dll" | Format-Table Name, Length, LastWriteTime -AutoSize
