# StartMenu 2.0

StartMenu used to replace only the Start menu. Now it can replace the taskbar too, and it has widgets, scenes and a new settings window. Everything new is optional: if you update from 1.0.10, your menu stays and the Windows taskbar stays until you turn ours on.

*Русский текст в конце.*

**[Try it in the browser](https://nkf-xxx.github.io/StartMenu/)** · [Tell us what is wrong or missing](https://nkf-xxx.github.io/StartMenu/feedback.html?lang=en&info=2.0.1)

<img src="https://raw.githubusercontent.com/NKF-XXX/StartMenu/main/docs/images/2.0/desk.webp" alt="StartMenu on a real desktop: tiles, a player and a solid taskbar over the wallpaper">

<sub>A real desktop in daily use: Studio style, 0 % opacity with blur, solid taskbar. The track, cities and other personal details are blurred.</sub>

## What is new

Each line opens: examples, pictures, and what was before.

<details>
<summary><b>Your own taskbar.</b> Islands you drag into place, at any edge of the screen</summary>
<br>

*For example:* leave only Start, the clock and the player, and move the bar to the top.

<img src="https://raw.githubusercontent.com/NKF-XXX/StartMenu/main/docs/images/2.0/bars_en.webp" alt="Islands, a solid strip and one plate">

<sub>One taskbar, three shapes: islands, a solid strip, one plate.</sub>

| Before | Now |
|---|---|
| Only the Windows taskbar | A taskbar of islands: apps, tray, clock, sound, player, timer, notes, cities, network speed, brightness, battery, monitor and more. Drag them into place |
| Always at the bottom | Bottom, top, left or right. Can hide always, or only when a window needs the space |
| — | On other monitors (new, not tested on two screens): a copy of the main bar without the tray, only Start, or a separate set of islands. By default the Windows taskbar stays there |
| One look | Islands, solid strip, strip with dividers, one plate, or a look that adapts |
| Reminders pop up over your work | “Waiting for you” collects finished renders, downloads and reminders in one place |
| — | A shelf for files, with compressing and converting pictures, sound and video |
| — | Volume of a single program: turn the wheel over its icon |
| — | <kbd>Win</kbd>+<kbd>1</kbd>…<kbd>9</kbd> with numbers shown while you hold Win |
| — | Your own islands: a folder with `island.json` and, if needed, a script |

Choose *Exit and restore the Windows taskbar* in the menu of our icon to go back.

</details>

<details>
<summary><b>Widgets.</b> Next to the menu, inside it, or on the desktop</summary>
<br>

*For example:* a task in the calendar opens the right project at ten in the morning.

<img src="https://raw.githubusercontent.com/NKF-XXX/StartMenu/main/docs/images/2.0/widgets_en.webp" alt="Widgets next to the menu">

<sub>System monitor, timer, clock and calendar around the menu.</sub>

| Before | Now |
|---|---|
| No widgets | Clock and calendar, player, volume mixer, system monitor, weather, notes, timer, clipboard, recent files, shelf, microphone, days left, electricity, AI limits, your own islands |
| — | Tasks in the calendar: repeats, reminders, and opening a program, file or link at the right time |
| — | Meetings from a calendar you link |
| — | Widgets can be stacked, folded into small squares and dragged out to the desktop |

</details>

<details>
<summary><b>Menu and search.</b> One tile opens a whole set of programs, and search does more than find</summary>
<br>

*Type this:* `12*7` gives 84, `5 km` gives miles, `youtube cats` searches on YouTube, `сфдс` is understood as “calc” typed in the wrong keyboard layout.

| Before | Now |
|---|---|
| Search for apps, settings and files | Also open windows, menu commands and StartMenu's own settings. Converts units, forgives typos, and sends “youtube …” or “wiki …” straight to the site |
| — | Click the empty search field for your last six searches. They stay on this computer and can be turned off |
| One tile, one program | A scene: one tile opens a set of programs and arranges their windows |
| A removed tile is gone | “Undo” for tiles, folders, groups, layers and widgets, and <kbd>Ctrl</kbd>+<kbd>Z</kbd> |
| A broken shortcut fails silently | Missing programs turn pale, and you can point to the new location |
| — | Recent projects of Unreal Engine and After Effects |
| — | “Text from screen”: select an area and its text goes to the clipboard |
| — | Works from the keyboard: Tab, arrows, Enter |

</details>

<details>
<summary><b>Look.</b> A fifth style and opacity from 0 to 100 %</summary>
<br>

<table><tr><td width="50%"><img src="https://raw.githubusercontent.com/NKF-XXX/StartMenu/main/docs/images/style-studio.png" alt="Before: 1.0"><br><b>Before: 1.0</b></td><td width="50%"><img src="https://raw.githubusercontent.com/NKF-XXX/StartMenu/main/docs/images/2.0/menu_en.webp" alt="Now: 2.0, light theme"><br><b>Now: 2.0, light theme</b></td></tr></table>

<table><tr><td width="50%"><img src="https://raw.githubusercontent.com/NKF-XXX/StartMenu/main/docs/images/2.0/clear_en.webp" alt="0 % opacity with blur"><br><b>0 % opacity with blur</b></td><td width="50%"><img src="https://raw.githubusercontent.com/NKF-XXX/StartMenu/main/docs/images/2.0/nolab_en.webp" alt="Tiles without names"><br><b>Tiles without names</b></td></tr></table>

The other four styles:

<table><tr><td width="50%"><img src="https://raw.githubusercontent.com/NKF-XXX/StartMenu/main/docs/images/2.0/style_classic_en.webp" alt="Classic"><br>Classic</td><td width="50%"><img src="https://raw.githubusercontent.com/NKF-XXX/StartMenu/main/docs/images/2.0/style_bento_en.webp" alt="Bento"><br>Bento</td></tr><tr><td width="50%"><img src="https://raw.githubusercontent.com/NKF-XXX/StartMenu/main/docs/images/2.0/style_fluent_en.webp" alt="Fluent"><br>Fluent</td><td width="50%"><img src="https://raw.githubusercontent.com/NKF-XXX/StartMenu/main/docs/images/2.0/style_glass_en.webp" alt="Glass"><br>Glass</td></tr></table>

| Before | Now |
|---|---|
| Four styles | Five: Glass is new. Bento and Fluent are redrawn |
| Menu only | Menu, taskbar, widgets and pop-ups share one style and background |
| — | Background opacity down to a real 0 %. Text picks a readable colour for your wallpaper |
| — | Live wallpapers keep moving under the menu |
| Dark or light | Also on a schedule: light by day, dark in the evening |
| — | The “Clean” preset: no background, only icons |
| — | The icon under the pointer grows smoothly. All animations are in one section and can be turned off at once |
| — | Your own icon for any program, in the menu and on the taskbar: PNG, JPG, ICO or an animated GIF. Right-click → *Change icon…* |

</details>

<details>
<summary><b>Settings and first start.</b> Search in ordinary words, and a reset can be undone</summary>
<br>

<table><tr><td width="50%"><img src="https://raw.githubusercontent.com/NKF-XXX/StartMenu/main/docs/images/settings.png" alt="Before: 1.0"><br><b>Before: 1.0</b></td><td width="50%"><img src="https://raw.githubusercontent.com/NKF-XXX/StartMenu/main/docs/images/2.0/settings_en.webp" alt="Now: 2.0"><br><b>Now: 2.0</b></td></tr></table>

<img src="https://raw.githubusercontent.com/NKF-XXX/StartMenu/main/docs/images/2.0/wizard_en.webp" alt="First page of the setup wizard" width="720">

<sub>First start: choose what to replace. “Restore as it was” is right there.</sub>

| Before | Now |
|---|---|
| One long window | Sections with tabs, and search in ordinary words |
| Hard to tell what you changed | A list of changed settings, a dot on changed tabs, reset for a line, a tab or a section |
| Reset is final | Reset can be undone, and a copy is saved before a full reset |
| Copy two files by hand to move to another PC | One file with the menu, look, taskbar and widgets, without personal data |
| — | “Is everything working?” shows problems and how to fix them |
| A setup wizard for the menu | Choose “Menu only” or “Menu and taskbar”, then five steps with a live picture |
| — | “Restore as it was”: one button brings back the Windows Start menu and taskbar. Your tiles are kept |
| An update is just a version number | Click the version number to see the release date and what is new, then update |
| Reports only on GitHub | A short feedback form, no account needed |

</details>

<details>
<summary><b>Fixes.</b> The Win key, clicks outside the menu, damaged settings, the installer</summary>
<br>

- No empty strip above the taskbar after a crash and restart (new in 2.0.1).
- The Win key no longer gets stuck, and the Windows Start menu no longer opens together with ours.
- If Windows silently drops the keyboard hook, StartMenu restores it.
- Optional helper: the menu also opens over administrator windows (asks for permission once).
- The menu closes with the first click outside it.
- A damaged settings file no longer overwrites the good backup.
- The installer also works on computers where it used to do nothing without a message.

</details>

<details>
<summary><b>Network.</b> No telemetry</summary>
<br>

No telemetry. On its own StartMenu only checks GitHub for updates, and you can turn that off. Weather, linked calendars, AI limits and website icons use the network only if you use them. [Full list](https://github.com/NKF-XXX/StartMenu/blob/main/docs/CODE_SIGNING.md#privacy)

</details>

## Before you install

- **Studio is the most polished style.** Classic, Bento, Fluent and Glass may have rough edges. If you see one, [send a report](https://nkf-xxx.github.io/StartMenu/feedback.html?lang=en&info=2.0.1) with the style name and a screenshot.
- Tested on Windows 11 26H2, on one computer with one screen. **The taskbar on other monitors is new and has not been tested on two real screens.** If you have two, [tell us how it works](https://nkf-xxx.github.io/StartMenu/feedback.html?lang=en&info=2.0.1).
- The installer is not signed. If Windows shows “Windows protected your PC”, choose *More info → Run anyway*. [Code signing policy](https://github.com/NKF-XXX/StartMenu/blob/main/docs/CODE_SIGNING.md)
- It uses more memory than before: about 70 MB with the taskbar on, measured on one computer.

<details>
<summary><b>По-русски</b></summary>
<br>

Раньше StartMenu заменяла только «Пуск». Теперь может заменить и панель задач, а ещё в ней есть виджеты, сцены и новое окно настроек. Всё новое — по желанию: при обновлении с 1.0.10 ваше меню остаётся, и панель Windows тоже, пока вы не включите нашу.

**[Попробовать в браузере](https://nkf-xxx.github.io/StartMenu/?lang=ru)** · [Написать, что не так или чего не хватает](https://nkf-xxx.github.io/StartMenu/feedback.html?lang=ru&info=2.0.1)

<sub>На снимке в начале: настоящий рабочий стол, на котором программой пользуются каждый день: стиль Studio, непрозрачность 0 % с размытием, сплошная панель. Трек, города и другое личное размыто.</sub>

### Что нового

Каждая строка раскрывается: примеры, картинки и что было раньше.

<details>
<summary><b>Своя панель задач.</b> Островки, которые вы расставляете сами, у любого края экрана</summary>
<br>

*Например:* оставьте только «Пуск», часы и плеер, а панель поднимите наверх.

<img src="https://raw.githubusercontent.com/NKF-XXX/StartMenu/main/docs/images/2.0/bars_ru.webp" alt="Островки, сплошная полоса и одна плашка">

<sub>Одна панель, три вида: островки, сплошная полоса, одна плашка.</sub>

| Было | Стало |
|---|---|
| Только панель Windows | Панель из островков: программы, трей, часы, звук, плеер, таймер, заметки, города, скорость интернета, яркость, батарея, монитор и другие. Переставляются мышью |
| Всегда внизу | Внизу, вверху, слева или справа. Может прятаться всегда или только когда мешает окну |
| — | На других мониторах (новое, на двух экранах не проверено): копия основной без трея, только «Пуск» или отдельный набор островков. По умолчанию там остаётся панель Windows |
| Один вид | Островки, сплошная полоса, полоса с чёрточками, одна плашка или по ситуации |
| Напоминания всплывают поверх работы | «Ждёт вас» собирает готовые рендеры, загрузки и напоминания в одном месте |
| — | Полка для файлов: сжать и сменить формат картинки, звука, видео |
| — | Громкость отдельной программы колесом над её значком |
| — | <kbd>Win</kbd>+<kbd>1</kbd>…<kbd>9</kbd>, номера видны, пока держите Win |
| — | Свои островки: папка с `island.json` и, если нужно, сценарием |

Вернуться к родной: в меню нашего значка «Выйти и вернуть панель Windows».

</details>

<details>
<summary><b>Виджеты.</b> Рядом с меню, внутри него или на рабочем столе</summary>
<br>

*Например:* дело в календаре само откроет нужный проект в десять утра.

<img src="https://raw.githubusercontent.com/NKF-XXX/StartMenu/main/docs/images/2.0/widgets_ru.webp" alt="Виджеты рядом с меню">

<sub>Монитор системы, таймер, часы и календарь вокруг меню.</sub>

| Было | Стало |
|---|---|
| Виджетов не было | Часы и календарь, плеер, микшер, монитор, погода, заметки, таймер, буфер обмена, недавние файлы, полка, микрофон, «Сколько осталось», электричество, лимиты ИИ, свои островки |
| — | Дела в календаре: повторы, напоминания, открытие программы, файла или ссылки вовремя |
| — | Встречи из подключённого календаря |
| — | Виджеты складываются в стопку, сворачиваются в квадратики и вытаскиваются на рабочий стол |

</details>

<details>
<summary><b>Меню и поиск.</b> Одна плитка открывает целый набор программ, а поиск умеет не только искать</summary>
<br>

*Наберите:* `12*7` — получите 84, `5 км` — мили, `ютуб котики` — поиск на YouTube, `vepsrf` — это «музыка» не в той раскладке, поиск поймёт.

| Было | Стало |
|---|---|
| Поиск программ, параметров и файлов | Ещё открытые окна, команды меню и настройки StartMenu. Переводит единицы, прощает опечатки, «ютуб …» и «вики …» ищут сразу на сайте |
| — | Щёлкните по пустому поиску — под ним последние шесть запросов. Хранятся только на этом компьютере, можно выключить |
| Одна плитка — одна программа | Сцена: одна плитка открывает набор программ и расставляет окна |
| Удалённая плитка пропадала | «Вернуть» для плиток, папок, групп, слоёв и виджетов, <kbd>Ctrl</kbd>+<kbd>Z</kbd> |
| Сломанный ярлык молчал | Пропавшие программы бледнеют, можно указать новое место |
| — | Недавние проекты Unreal Engine и After Effects |
| — | «Текст с экрана»: выделите область, текст окажется в буфере |
| — | Управление с клавиатуры: Tab, стрелки, Enter |

</details>

<details>
<summary><b>Вид.</b> Пятый стиль и непрозрачность от 0 до 100 %</summary>
<br>

<table><tr><td width="50%"><img src="https://raw.githubusercontent.com/NKF-XXX/StartMenu/main/docs/images/ru/style-studio.png" alt="Было: 1.0"><br><b>Было: 1.0</b></td><td width="50%"><img src="https://raw.githubusercontent.com/NKF-XXX/StartMenu/main/docs/images/2.0/menu_ru.webp" alt="Стало: 2.0, светлая тема"><br><b>Стало: 2.0, светлая тема</b></td></tr></table>

<table><tr><td width="50%"><img src="https://raw.githubusercontent.com/NKF-XXX/StartMenu/main/docs/images/2.0/clear_ru.webp" alt="Непрозрачность 0 % с размытием"><br><b>Непрозрачность 0 % с размытием</b></td><td width="50%"><img src="https://raw.githubusercontent.com/NKF-XXX/StartMenu/main/docs/images/2.0/nolab_ru.webp" alt="Плитки без подписей"><br><b>Плитки без подписей</b></td></tr></table>

Остальные четыре стиля:

<table><tr><td width="50%"><img src="https://raw.githubusercontent.com/NKF-XXX/StartMenu/main/docs/images/2.0/style_classic_ru.webp" alt="Классический"><br>Классический</td><td width="50%"><img src="https://raw.githubusercontent.com/NKF-XXX/StartMenu/main/docs/images/2.0/style_bento_ru.webp" alt="Bento"><br>Bento</td></tr><tr><td width="50%"><img src="https://raw.githubusercontent.com/NKF-XXX/StartMenu/main/docs/images/2.0/style_fluent_ru.webp" alt="Fluent"><br>Fluent</td><td width="50%"><img src="https://raw.githubusercontent.com/NKF-XXX/StartMenu/main/docs/images/2.0/style_glass_ru.webp" alt="Стекло"><br>Стекло</td></tr></table>

| Было | Стало |
|---|---|
| Четыре стиля | Пять: новое «Стекло». Bento и Fluent перерисованы |
| Только меню | Меню, панель, виджеты и окошки в одном стиле, с общим фоном |
| — | Непрозрачность фона до настоящего 0 %. Текст сам подбирает читаемый цвет под обои |
| — | Живые обои движутся и под меню |
| Тёмная или светлая тема | Ещё по расписанию: днём светлая, вечером тёмная |
| — | Набор «Чистый»: без фона, одни значки |
| — | Значок под курсором плавно растёт. Все анимации в одном разделе, их можно выключить разом |
| — | Свой значок для любой программы, в меню и на панели: PNG, JPG, ICO или живая гифка. Правый щелчок → «Сменить значок…» |

</details>

<details>
<summary><b>Настройки и первый запуск.</b> Поиск обычными словами, а сброс можно отменить</summary>
<br>

<table><tr><td width="50%"><img src="https://raw.githubusercontent.com/NKF-XXX/StartMenu/main/docs/images/ru/settings.png" alt="Было: 1.0"><br><b>Было: 1.0</b></td><td width="50%"><img src="https://raw.githubusercontent.com/NKF-XXX/StartMenu/main/docs/images/2.0/settings_ru.webp" alt="Стало: 2.0"><br><b>Стало: 2.0</b></td></tr></table>

<img src="https://raw.githubusercontent.com/NKF-XXX/StartMenu/main/docs/images/2.0/wizard_ru.webp" alt="Первая страница мастера" width="720">

<sub>Первый запуск: выберите, что заменить. «Вернуть как было» — тут же.</sub>

| Было | Стало |
|---|---|
| Одно длинное окно | Разделы с вкладками и поиск обычными словами |
| Непонятно, что изменено | Список изменённого, точка у вкладок, сброс строки, вкладки или раздела |
| Сброс навсегда | Сброс можно отменить, перед полным сохраняется копия |
| Для переноса надо копировать два файла | Один файл: меню, вид, панель и виджеты, без личного |
| — | «Всё ли работает» показывает, что не так и как исправить |
| Мастер только для меню | Выбор «Только меню» или «Меню и панель», дальше пять шагов с живой картинкой |
| — | «Вернуть как было»: одна кнопка вернёт «Пуск» и панель Windows. Плитки сохранятся |
| Об обновлении известен только номер | Щёлкните по номеру версии: дата выпуска, что нового и кнопка «Обновить» |
| Написать можно только на GitHub | Короткая форма отзыва, без регистрации |

</details>

<details>
<summary><b>Исправления.</b> Клавиша Win, щелчок мимо меню, испорченные настройки, установщик</summary>
<br>

- После сбоя и перезапуска над панелью больше не остаётся пустой полосы (новое в 2.0.1).
- Клавиша Win больше не залипает, родной «Пуск» не открывается вместе с нашим.
- Если Windows молча отключила перехват клавиш, StartMenu его восстанавливает.
- Необязательный помощник: меню открывается и поверх окон администратора (один раз спросит разрешение).
- Меню закрывается с первого щелчка мимо.
- Испорченный файл настроек больше не затирает хорошую копию.
- Установщик работает и там, где раньше молча ничего не ставил.

</details>

<details>
<summary><b>Сеть.</b> Телеметрии нет</summary>
<br>

Телеметрии нет. Сама по себе программа обращается только к GitHub за обновлениями, это можно отключить. Погода, календарь по ссылке, лимиты ИИ и значки сайтов ходят в сеть, только если вы ими пользуетесь. [Полный список](https://github.com/NKF-XXX/StartMenu/blob/main/docs/CODE_SIGNING.md#privacy)

</details>

### Прежде чем ставить

- **Лучше всего проработан стиль Studio.** В Классическом, Bento, Fluent и «Стекле» возможны огрехи. Заметили — [напишите](https://nkf-xxx.github.io/StartMenu/feedback.html?lang=ru&info=2.0.1), укажите стиль и приложите снимок.
- Проверено на Windows 11 26H2, на одном компьютере с одним экраном. **Панель на других мониторах новая и на двух настоящих экранах ещё не проверена.** Если у вас их два, [напишите, как работает](https://nkf-xxx.github.io/StartMenu/feedback.html?lang=ru&info=2.0.1).
- Установщик не подписан. Если появится окно «Система Windows защитила ваш компьютер», нажмите «Подробнее → Выполнить в любом случае». [Code signing policy](https://github.com/NKF-XXX/StartMenu/blob/main/docs/CODE_SIGNING.md)
- Памяти нужно больше, чем раньше: около 70 МБ с включённой панелью, замер на одном компьютере.

</details>
