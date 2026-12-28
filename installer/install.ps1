# Установка StartMenu (запускается установщиком). Без прав администратора: всё ставится для текущего пользователя.
param(
    [string]$Target = "$env:LOCALAPPDATA\Programs\StartMenu",
    [switch]$Quiet,       # без сообщений
    [switch]$NoRegistry,  # без ярлыков, автозапуска и записи в «Установленных приложениях», запущенное не закрывать (для проверки)
    [switch]$NoLaunch     # не запускать после установки
)
$ErrorActionPreference = 'Stop'
# Автообновление запускает установщик молча: сообщения не нужны, программа сама перезапустится
if ($env:STARTMENU_QUIET -eq '1') { $Quiet = $true }
Add-Type -AssemblyName System.Windows.Forms
function Say([string]$text, [string]$icon = 'Information') {
    if (-not $Quiet) { [Windows.Forms.MessageBox]::Show($text, 'StartMenu', 'OK', $icon) | Out-Null }
}
# Сообщения — по-русски для русской Windows, иначе по-английски (сама программа выберет язык сама)
$ru = (Get-UICulture).TwoLetterISOLanguageName -in 'ru', 'be', 'kk'
function T([string]$r, [string]$e) { if ($ru) { $r } else { $e } }
$exe = Join-Path $Target 'StartMenu.exe'
$new = "$Target.new"
try {
    $here = Split-Path -Parent $MyInvocation.MyCommand.Path
    $version = (Get-Content (Join-Path $here 'version.txt') -Raw).Trim()
    $firstRun = -not (Test-Path "$env:APPDATA\StartMenu\settings.json")

    # Сначала распаковываем рядом: битый архив или полный диск не тронут то, что уже стоит
    Remove-Item -LiteralPath $new -Recurse -Force -ErrorAction SilentlyContinue
    Expand-Archive -Path (Join-Path $here 'payload.zip') -DestinationPath $new -Force
    if (-not (Test-Path -LiteralPath (Join-Path $new 'StartMenu.exe'))) { throw (T 'В установщике нет программы.' 'The installer contains no program.') }

    # Если StartMenu уже запущен (обновление) — закрываем, иначе файлы заняты.
    if (-not $NoRegistry) {
    Get-Process StartMenu -ErrorAction SilentlyContinue | Stop-Process -Force -ErrorAction SilentlyContinue
    # Помощник для окон администратора нам не остановить (у него права выше) — он сам выходит через ~4 с после программы
    for ($i = 0; $i -lt 40 -and (Get-Process StartMenu -ErrorAction SilentlyContinue); $i++) { Start-Sleep -Milliseconds 250 }
    Start-Sleep -Milliseconds 300
    }

    New-Item -ItemType Directory -Force $Target | Out-Null
    Copy-Item -Path (Join-Path $new '*') -Destination $Target -Recurse -Force
    Remove-Item -LiteralPath $new -Recurse -Force -ErrorAction SilentlyContinue

    if (-not $NoRegistry) {
        # Ярлыки в меню «Пуск» Windows (по ним и поиск Windows находит программу)
        $programs = [Environment]::GetFolderPath('Programs')
        $sh = New-Object -ComObject WScript.Shell
        $icon = "$exe,-210"   # номер значка из src\app.rc: по номеру Windows не возьмёт старую картинку из кэша
        $l = $sh.CreateShortcut((Join-Path $programs 'StartMenu.lnk'))
        $l.TargetPath = $exe; $l.WorkingDirectory = $Target; $l.IconLocation = $icon
        $l.Description = (T 'Своё меню «Пуск»' 'Custom Start menu'); $l.Save()
        $l = $sh.CreateShortcut((Join-Path $programs ((T 'Настройки StartMenu' 'StartMenu Settings') + '.lnk')))
        $l.TargetPath = $exe; $l.Arguments = '--settings'; $l.WorkingDirectory = $Target
        $l.IconLocation = $icon; $l.Description = (T 'Настройки меню «Пуск»' 'Start menu settings'); $l.Save()

        # Ярлык на рабочем столе — только при первой установке: удалённый человеком при обновлении не возвращаем
        if ($firstRun) {
            $l = $sh.CreateShortcut((Join-Path ([Environment]::GetFolderPath('Desktop')) 'StartMenu.lnk'))
            $l.TargetPath = $exe; $l.WorkingDirectory = $Target; $l.IconLocation = $icon
            $l.Description = (T 'Своё меню «Пуск»' 'Custom Start menu'); $l.Save()
        }

        # Автозапуск (то же имя, что использует сама программа). При обновлении выключенный человеком не включаем
        $run = 'HKCU:\Software\Microsoft\Windows\CurrentVersion\Run'
        if ($firstRun -or (Get-ItemProperty $run -Name 'StartMenu' -ErrorAction SilentlyContinue)) {
            Set-ItemProperty $run -Name 'StartMenu' -Value "`"$exe`""
        }

        # Запись в «Установленных приложениях» — чтобы удалить штатно
        $u = 'HKCU:\Software\Microsoft\Windows\CurrentVersion\Uninstall\StartMenu.App'
        New-Item $u -Force | Out-Null
        $sizeKb = [int]((Get-ChildItem $Target -Recurse -File | Measure-Object Length -Sum).Sum / 1KB)
        Set-ItemProperty $u -Name DisplayName -Value 'StartMenu'
        Set-ItemProperty $u -Name DisplayVersion -Value $version
        Set-ItemProperty $u -Name Publisher -Value 'StartMenu'
        Set-ItemProperty $u -Name DisplayIcon -Value "$exe,0"
        Set-ItemProperty $u -Name InstallLocation -Value $Target
        Set-ItemProperty $u -Name UninstallString -Value "powershell.exe -NoProfile -ExecutionPolicy Bypass -WindowStyle Hidden -File `"$Target\uninstall.ps1`""
        Set-ItemProperty $u -Name NoModify -Value 1 -Type DWord
        Set-ItemProperty $u -Name NoRepair -Value 1 -Type DWord
        Set-ItemProperty $u -Name EstimatedSize -Value $sizeKb -Type DWord
    }

    if (-not $NoLaunch) { Start-Process $exe -WorkingDirectory $Target }
    # При первой установке программа сама откроет мастер настройки — лишнее окно не показываем
    if (-not $firstRun) {
        Say (T "StartMenu $version установлен.`n`nМеню открывается клавишей Win или кнопкой «Пуск».`nНастройки — правой кнопкой по значку в трее.`n`nПапка программы:`n$Target" `
               "StartMenu $version is installed.`n`nOpen the menu with the Win key or the Start button.`nSettings — right-click the tray icon.`n`nProgram folder:`n$Target")
    }
}
catch {
    $why = $_.Exception.Message
    Remove-Item -LiteralPath $new -Recurse -Force -ErrorAction SilentlyContinue
    # Прежняя версия на месте — запускаем её: человек не должен остаться без меню и панели
    if (-not $NoLaunch -and -not $NoRegistry -and (Test-Path -LiteralPath $exe) -and -not (Get-Process StartMenu -ErrorAction SilentlyContinue)) { Start-Process $exe -WorkingDirectory $Target -ErrorAction SilentlyContinue }
    Say ((T "Не удалось установить StartMenu:`n`n" "Could not install StartMenu:`n`n") + $why) 'Error'
    exit 1
}