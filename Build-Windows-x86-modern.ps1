[CmdletBinding()]
param(
    [ValidateSet("Debug","Release","SoftRelease")]
    [string]$Configuration = "Release",
    [switch]$SkipDirectXInstall
)

$ErrorActionPreference = "Stop"
Set-StrictMode -Version Latest

function Fail([string]$Message) {
    Write-Host "BUILD FAILED: $Message" -ForegroundColor Red
    exit 1
}
function Find-DirectXSDK {
    $roots = @()
    if ($env:DXSDK_DIR) { $roots += $env:DXSDK_DIR.TrimEnd('\') }
    foreach ($key in @("HKLM:\SOFTWARE\WOW6432Node\Microsoft\DirectX","HKLM:\SOFTWARE\Microsoft\DirectX")) {
        if (Test-Path $key) {
            $v = Get-ItemProperty -Path $key -ErrorAction SilentlyContinue
            $installPathProperty = if ($null -ne $v) { $v.PSObject.Properties['InstallPath'] } else { $null }
            if ($null -ne $installPathProperty -and $installPathProperty.Value) {
                $roots += ([string]$installPathProperty.Value).TrimEnd('\')
            }
        }
    }
    $roots += "${env:ProgramFiles(x86)}\Microsoft DirectX SDK (June 2010)"
    $roots += "$env:ProgramFiles\Microsoft DirectX SDK (June 2010)"
    foreach ($r in ($roots | Select-Object -Unique)) {
        if ($r -and (Test-Path (Join-Path $r "Include\D3dx9tex.h")) -and
            (Test-Path (Join-Path $r "Lib\x86\d3dx9.lib")) -and
            (Test-Path (Join-Path $r "Lib\x86\dsound.lib"))) { return $r }
    }
    return $null
}
function Install-DirectXSDK {
    $cache = Join-Path $env:TEMP "CarnivoresCE-Dependencies"
    New-Item -ItemType Directory -Path $cache -Force | Out-Null
    $installer = Join-Path $cache "DXSDK_Jun10.exe"
    $sha1 = "495AD05AE5FC4ECD76B53A69A35BACB66D958608"
    if (-not (Test-Path $installer) -or (Get-FileHash $installer -Algorithm SHA1).Hash -ne $sha1) {
        Write-Host "Baixando DirectX SDK June 2010 da Microsoft..." -ForegroundColor Cyan
        [Net.ServicePointManager]::SecurityProtocol = [Net.SecurityProtocolType]::Tls12
        $url = "https://download.microsoft.com/download/A/E/7/AE743F1F-632B-4809-87A9-AA1BB3458E31/DXSDK_Jun10.exe"
        Invoke-WebRequest -Uri $url -OutFile $installer -UseBasicParsing
        if ((Get-FileHash $installer -Algorithm SHA1).Hash -ne $sha1) {
            Remove-Item $installer -Force
            Fail "O hash do instalador DirectX SDK não corresponde ao esperado."
        }
    }
    Write-Host "O instalador do DirectX SDK será aberto. Conclua a instalação e retorne aqui."
    Start-Process -FilePath $installer -Wait
    return Find-DirectXSDK
}

$repo = $PSScriptRoot
$sln = Join-Path $repo "Carnivores-CE-modern.sln"
if (-not (Test-Path $sln)) { Fail "Carnivores-CE-modern.sln não está nesta pasta. Extraia os arquivos do pacote na raiz do repositório." }
if (-not (Test-Path (Join-Path $repo "engine\CE_RenderGL.cpp")) -or
    -not (Test-Path (Join-Path $repo "sound\Audio.cpp"))) {
    Fail "Os fontes originais não foram encontrados. O pacote deve ser extraído sobre a raiz de Carnivores-CE-R36."
}

$vswhere = Join-Path ${env:ProgramFiles(x86)} "Microsoft Visual Studio\Installer\vswhere.exe"
if (-not (Test-Path $vswhere)) { Fail "vswhere.exe não foi encontrado. Repare sua instalação do Visual Studio e inclua 'Desenvolvimento para desktop com C++'." }
$vsPath = (& $vswhere -latest -products "*" -property installationPath 2>$null | Select-Object -First 1)
if (-not $vsPath) { Fail "Nenhuma instalação do Visual Studio foi localizada." }

$msbuild = Join-Path $vsPath "MSBuild\Current\Bin\MSBuild.exe"
$msvcRoot = Join-Path $vsPath "VC\Tools\MSVC"
if (-not (Test-Path $msbuild) -or -not (Test-Path $msvcRoot)) {
    Fail "MSBuild ou MSVC não encontrado em $vsPath. No Visual Studio Installer, instale 'Desenvolvimento para desktop com C++' e MSVC x86/x64."
}
$compiler = Get-ChildItem -Path $msvcRoot -Filter cl.exe -File -Recurse -ErrorAction SilentlyContinue |
    Where-Object { $_.FullName -match '\\Hostx64\\x86\\cl\.exe$' } | Select-Object -First 1
if (-not $compiler) {
    Fail "Compilador x86 (Hostx64\x86\cl.exe) ausente. No Visual Studio Installer, adicione MSVC x86/x64 build tools."
}

Write-Host "Visual Studio: $vsPath" -ForegroundColor Green
Write-Host "MSBuild       : $msbuild"
Write-Host "Compilador x86: $($compiler.FullName)"

$kitsKey = "HKLM:\SOFTWARE\Microsoft\Windows Kits\Installed Roots"
$kitsRoot = $null
if (Test-Path $kitsKey) {
    $kitsProperties = Get-ItemProperty $kitsKey -ErrorAction SilentlyContinue
    $kitsRootProperty = if ($null -ne $kitsProperties) { $kitsProperties.PSObject.Properties['KitsRoot10'] } else { $null }
    if ($null -ne $kitsRootProperty) { $kitsRoot = $kitsRootProperty.Value }
}
if (-not $kitsRoot) { Fail "Windows 10/11 SDK não encontrado. Abra Visual Studio Installer > Modificar > Componentes individuais e instale um Windows 10/11 SDK." }
$kitInclude = Join-Path $kitsRoot "Include"
$kitLib = Join-Path $kitsRoot "Lib"
$validSdk = $false
if (Test-Path $kitInclude) {
    foreach ($v in (Get-ChildItem $kitInclude -Directory | Sort-Object Name -Descending)) {
        if ((Test-Path (Join-Path $v.FullName "um\Windows.h")) -and
            (Test-Path (Join-Path $kitLib "$($v.Name)\um\x86\kernel32.lib"))) { $validSdk = $true; break }
    }
}
if (-not $validSdk) { Fail "Windows SDK incompleto: faltam headers ou bibliotecas Win32/x86. Instale um Windows 10/11 SDK pelo Visual Studio Installer." }

$dx = Find-DirectXSDK
if (-not $dx) {
    if ($SkipDirectXInstall) { Fail "DirectX SDK June 2010 não encontrado (D3DX9/DirectSound). Remova -SkipDirectXInstall para baixá-lo." }
    $dx = Install-DirectXSDK
}
if (-not $dx) { Fail "DirectX SDK não foi detectado após a instalação." }
$env:DXSDK_DIR = $dx.TrimEnd('\') + '\'
Write-Host "DirectX SDK   : $dx" -ForegroundColor Green

$outDir = Join-Path $repo "artifacts\Windows-x86"
New-Item -ItemType Directory -Path $outDir -Force | Out-Null
$log = Join-Path $outDir "msbuild.log"

Write-Host "`nCompilando Carnivores CE ($Configuration / Win32)..." -ForegroundColor Cyan
& $msbuild $sln /m "/p:Configuration=$Configuration" "/p:Platform=Win32" /v:minimal "/flp:logfile=$log;verbosity=normal"
if ($LASTEXITCODE -ne 0) {
    Write-Host "`nÚltimas linhas do log:" -ForegroundColor Yellow
    if (Test-Path $log) { Get-Content $log -Tail 80 }
    Fail "MSBuild terminou com código $LASTEXITCODE. Consulte $log"
}

$exe = Join-Path $outDir $(switch ($Configuration) { "Release" { "V_GL.REN" } "SoftRelease" { "V_SOFT.REN" } default { "V_GL_DEBUG.REN" } })
$dll = Join-Path $outDir $(if ($Configuration -eq "Debug") { "A_SOFT_DEBUG.DLL" } else { "A_SOFT.DLL" })
if (-not (Test-Path $exe)) { Fail "Executável não encontrado: $exe" }
if (-not (Test-Path $dll)) { Fail "DLL de áudio não encontrada: $dll" }

if ($Configuration -eq "Release") {
    Copy-Item $exe (Join-Path $outDir "Carnivores.exe") -Force
    Write-Host "`nBuild concluído!" -ForegroundColor Green
    Write-Host "Executável: $exe"
    Write-Host "Alias     : $(Join-Path $outDir 'Carnivores.exe')"
    Write-Host "Áudio     : $dll"
    Write-Host "NOTA: Release agora é o renderer OpenGL (V_GL.REN); o antigo DX9 foi descartado. O launcher completo é o CarnivoresMenu.exe (projeto menu/)."
} elseif ($Configuration -eq "SoftRelease") {
    Copy-Item $exe (Join-Path $outDir "CarnivoresSoft.exe") -Force
    Write-Host "`nBuild SoftRelease concluído!" -ForegroundColor Green
    Write-Host "Executável: $exe"
    Write-Host "Alias     : $(Join-Path $outDir 'CarnivoresSoft.exe')"
    Write-Host "Áudio     : $dll"
    Write-Host "Este é o build jogável: renderer software (DirectDraw) completo."
} else {
    Write-Host "`nBuild Debug concluído!" -ForegroundColor Green
}
Write-Host "Log: $log"
Write-Host "Os dados originais do jogo (HUNTDAT e demais arquivos) não são incluídos no build."
