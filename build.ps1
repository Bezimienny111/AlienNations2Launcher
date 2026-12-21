param([ValidateSet('Both', 'DX11', 'Vulkan')] [string]$Renderer = 'Both')
$ErrorActionPreference = 'Stop'
Push-Location $PSScriptRoot
try {
    foreach ($name in 'DX11', 'Vulkan') {
        if ($Renderer -ne 'Both' -and $Renderer -ne $name) { continue }
        $vk = if ($name -eq 'Vulkan') { 'ON' } else { 'OFF' }
        cmake -S renderer -B "build/$name" -A Win32 "-DAN2_VULKAN=$vk"
        if ($LASTEXITCODE) { throw "CMake configure failed ($name)" }
        cmake --build "build/$name" --config Release
        if ($LASTEXITCODE) { throw "Compilation failed ($name)" }
        cmake --install "build/$name" --config Release --prefix "$PSScriptRoot/bin/$name"
        if ($LASTEXITCODE) { throw "Install failed ($name)" }
    }
    $framework = Join-Path $env:WINDIR 'Microsoft.NET\Framework\v4.0.30319'
    & "$framework\csc.exe" /nologo /target:winexe /optimize+ /codepage:65001 "/out:bin\AN2 Launcher.exe" `
        "/lib:$framework\WPF" /r:WindowsBase.dll,PresentationCore.dll,PresentationFramework.dll `
        /r:System.Xaml.dll,System.Windows.Forms.dll /resource:launcher\Launcher.xaml,Launcher.xaml `
        launcher\Launcher.cs launcher\GameCopy.cs
    if ($LASTEXITCODE) { throw 'Launcher compilation failed' }
    Write-Host "OK - $PSScriptRoot\bin\AN2 Launcher.exe"
} finally {
    Pop-Location
}
