// Раздел «Панель задач»: включение своей панели, оформление, элементы и значки трея.
#include "Sections.h"
#include "../PanelScreen.h"
#include "../Lang.h"
#include "../SettingsWindow.h"
#include "../TaskbarModel.h"
#include "../WidgetCatalog.h"
#include "../TrayIcons.h"
#include "../Notifications.h"
#include "../ClaudeHooks.h"
#include "../Shell.h"
#include "../SysControl.h"
#include "../CalendarFeed.h"
#include "SidebarEditor.h"
#include "CityEditor.h"
#include "IslandEditor.h"
#include "../UserIsland.h"
#include "DragRow.h"
#include "Previews.h"

#include <QComboBox>
#include <QCoreApplication>
#include <QScrollArea>
#include <QScrollBar>
#include <QDir>
#include <QFileInfo>
#include <QFileIconProvider>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLineEdit>
#include <QDateTime>
#include <QLabel>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QSet>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>
#include <algorithm>
#include <cmath>
#include <functional>

namespace
{
    QString title() { return TXT("Панель задач"); }

    // Эскиз вида панели (taskbarLook 0…4): только низ экрана, крупно, на обоях — в просветах между плашками
    // видно стол, и пять видов различаются силуэтом, а не оттенком серого
    class PanelLookPreview : public PreviewWidget
    {
    public:
        using PreviewWidget::PreviewWidget;

    protected:
        void paintPreview(QPainter& p, const QRectF& r) override
        {
            const bool light = look().light;
            paintWallpaper(p, r);
            if (variant() != 4)
            {
                paintBar(p, r, variant(), light, false);
                return;
            }
            // «По ситуации»: слева рабочий стол с плашкой, справа развёрнутое окно и сплошная полоса
            const qreal mid = std::round(r.center().x());
            p.save();
            p.setClipRect(QRectF(r.left(), r.top(), mid - r.left(), r.height()), Qt::IntersectClip);
            paintBar(p, r, 3, light, true);
            p.restore();
            p.save();
            p.setClipRect(QRectF(mid, r.top(), r.right() - mid, r.height()), Qt::IntersectClip);
            p.fillRect(r, light ? QColor(0xF4, 0xF5, 0xF7) : QColor(0x45, 0x48, 0x50));
            p.fillRect(QRectF(mid, r.top(), r.width(), r.height() * 0.18), light ? QColor(0xD5, 0xD8, 0xDE) : QColor(0x60, 0x64, 0x6E));
            paintBar(p, r, 1, light, true);
            p.restore();
        }

    private:
        // split — картинка разрезана посередине: значки расступаются, чтобы стык их не задевал
        static void paintBar(QPainter& p, const QRectF& r, int kind, bool light, bool split)
        {
            const QColor surf = light ? QColor(0xFC, 0xFD, 0xFE) : QColor(0x12, 0x13, 0x16);
            const QColor ink = light ? QColor(0x23, 0x26, 0x2C) : QColor(0xF0, 0xF1, 0xF4);
            const qreal h = std::round(r.height() * 0.40);
            // Плавающие виды отступают от края, полоса прижата к нему
            const bool floating = kind == 0 || kind == 3;
            const QRectF bar(r.left(), r.bottom() - h - (floating ? h * 0.22 : 0), r.width(), h);
            const qreal y = bar.center().y(), w = r.width();
            // Три группы: плеер, программы, часы (в долях ширины)
            const QRectF g[3] = {{r.left() + w * 0.03, bar.top(), w * 0.22, h},
                                 {r.left() + w * 0.28, bar.top(), w * 0.44, h},
                                 {r.left() + w * 0.75, bar.top(), w * 0.22, h}};
            // u — сторона «значка»: четыре значка с промежутками и полями обязаны помещаться в средний остров
            const qreal u = std::floor(qMin(h * 0.38, g[1].width() / 6.4)), gap = u * 0.4, pad = u * 0.6;
            p.setPen(Qt::NoPen);
            p.setBrush(surf);
            if (kind == 0)
                for (const QRectF& i : g)
                    p.drawRoundedRect(i, h * 0.3, h * 0.3);
            else if (kind == 3)
                p.drawRoundedRect(QRectF(g[0].topLeft(), g[2].bottomRight()), h * 0.5, h * 0.5);
            else
                p.fillRect(bar, surf);
            if (kind == 2)
            {
                QColor c = ink;
                c.setAlphaF(0.75f);
                for (int i = 0; i < 2; ++i)
                    p.fillRect(QRectF(std::round((g[i].right() + g[i + 1].left()) / 2) - 1, std::round(y - h * 0.32), 2, std::round(h * 0.64)), c);
            }
            // Содержимое: плеер, четыре программы, часы
            p.setBrush(stubColor(3));
            p.drawRoundedRect(QRectF(g[0].left() + pad, y - u / 2, u, u), 2, 2);
            QColor soft = ink;
            soft.setAlphaF(0.6f);
            p.setBrush(soft);
            p.drawRoundedRect(QRectF(g[0].left() + pad + u + gap, y - 1, qMax<qreal>(3, g[0].width() - 2 * pad - u - gap), 2), 1, 1);
            const qreal middle = split ? u * 1.4 : gap;                  // между вторым и третьим значком
            const qreal first = g[1].center().x() - middle / 2 - 2 * u - gap;
            for (int i = 0; i < 4; ++i)
            {
                p.setBrush(stubColor(i));
                p.drawRoundedRect(QRectF(first + i * (u + gap) + (i > 1 ? middle - gap : 0), y - u / 2, u, u), 2, 2);
            }
            p.setBrush(ink);
            p.drawRoundedRect(QRectF(g[2].center().x() - g[2].width() * 0.25, y - u * 0.4, g[2].width() * 0.5, 2), 1, 1);
            p.setBrush(soft);
            p.drawRoundedRect(QRectF(g[2].center().x() - g[2].width() * 0.32, y + u * 0.25, g[2].width() * 0.64, 2), 1, 1);
        }
    };

    // «Недавние файлы в меню значка» — настройка значков панели, поэтому живёт здесь. Id и ключ прежние.
    SettingInfo recentInfo()
    {
        return {QStringLiteral("window.recentProjects"), TXT("Недавние файлы в меню значка"),
                TXT("Последние файлы программы в меню её значка на панели. Проекты Unreal Engine и After Effects — ещё и в меню программ и в поиске."),
                TXT("проекты недавние unreal after effects uproject aep")};
    }

    SectionIndex index()
    {
        return {
            {QStringLiteral("taskbar.enabled"), TXT("Своя панель задач"),
             TXT("Собственная панель у любого края экрана: «Пуск», программы, часы и другие элементы. Появляется сразу, перезапускать ничего не нужно."),
             TXT("панель задач таскбар taskbar пуск часы внизу экрана включить") + QLatin1Char(' ') + TXT("убрать панель вернуть обычную")},
            {QStringLiteral("taskbar.hideNative"), TXT("Прятать родную панель Windows"),
             TXT("Панель Windows будет прятаться сама. При выходе из программы или сбое всё возвращается как было."),
             TXT("родная панель задач скрыть автоскрытие windows таскбар")},
            {QStringLiteral("taskbar.side"), TXT("Где стоит панель"), TXT("Меню «Пуск», превью и окошки раскрываются от неё. Слева и справа островки стоят столбиком; их места запоминаются отдельно."),
             TXT("панель сверху снизу слева справа сбоку вертикальная положение край экрана верх")},
            {QStringLiteral("taskbar.screens"), TXT("На других мониторах"),
             TXT("Повтор показывает те же островки, кроме значков трея. «Отдельный набор» — другие островки, без «Пуска»: добавляйте их правой кнопкой на самой второй панели.")
                 + (PanelScreen::extra().isEmpty() ? QLatin1Char(' ') + TXT("Сейчас монитор один: выбор сработает, когда подключите второй.") : QString()),
             TXT("второй монитор экран дисплей несколько мониторов дублировать повтор панель")},
            {QStringLiteral("taskbar.screenApps"), TXT("Где показывать окна"),
             TXT("Кнопка программы переезжает на панель того монитора, куда вы перенесли окно. Закреплённые программы видны на всех панелях."),
             TXT("второй монитор окна программы кнопки свои все")},
            {QStringLiteral("taskbar.autoHide"), TXT("Прятать панель"),
             TXT("Спрятанная панель выезжает, когда вы подводите мышь к её краю экрана или открываете меню «Пуск». Над игрой на весь экран не появляется."),
             TXT("автоскрытие скрывать прятать панель выезжает мышь край экрана")},
            {QStringLiteral("taskbar.reserve"), TXT("Резервировать место на экране"),
             TXT("Включено: развёрнутые окна не заезжают под панель. Выключено: панель плавает поверх окон, под островами видно рабочий стол и окна."),
             TXT("резерв место appbar окна перекрывают")},
            {QStringLiteral("taskbar.match"), TXT("Фон панели и меню"), TXT("Одинаковый у панели и меню «Пуск» или у каждого свой"),
             TXT("непрозрачность прозрачность прозрачный фон панель")},
            {QStringLiteral("taskbar.blur"), TXT("Размытие фона"), TXT("Матовое стекло под панелью"), TXT("непрозрачность прозрачность фон панель")},
            {QStringLiteral("taskbar.opacity"), TXT("Непрозрачность панели"), TXT("Меньше — сквозь панель видны обои. Действует на все виды"),
             TXT("непрозрачность прозрачность прозрачный фон панель")},
            {QStringLiteral("taskbar.look"), TXT("Вид панели"),
             TXT("На чём лежат группы элементов: каждая на своём острове, все на одной сплошной полосе или на общей плашке. Группы двигаются мышью в любом виде, их места общие."),
             TXT("вид панели острова сплошная полоса плашка чёрточки разделители фон слитная единая по ситуации развёрнутое окно")},
            {QStringLiteral("taskbar.style"), TXT("Оформление островов"),
             TXT("Как у выбранного стиля меню или свой вид: Классический, Studio, Bento, Fluent."),
             TXT("стиль оформление острова панель вид studio bento fluent классический скругление шрифт")},
            {QStringLiteral("taskbar.accent"), TXT("Акцент панели"),
             TXT("Монохром: активные плитки, ползунки и отметки всплывающих панелей — белые или серые. Цвет акцента красит их выбранным цветом. Сигналы (звук выключен, ошибка, лимит от 80%) всегда оранжевые."),
             TXT("акцент цвет монохром панель плитки ползунки всплывающие панели выделение оранжевый")},
            {QStringLiteral("taskbar.theme"), TXT("Тема панели"),
             TXT("Как у меню: панель меняет тему вместе с меню (в том числе по кнопке «солнце/луна» на боковой панели). Или своя: тёмная, светлая либо как в Windows."),
             TXT("тема панели светлая тёмная темная как у меню windows солнце луна оформление цвет")},
            {QStringLiteral("taskbar.items"), TXT("Элементы панели"),
             TXT("Что показывать на своей панели задач и в каком порядке: «Пуск», программы, язык, сеть, звук, батарея, часы и другое."),
             TXT("элементы панель порядок виджеты часы язык сеть звук батарея программы окна ширина ячейки") + QLatin1Char(' ') + TXT("вайфай wi-fi интернет")},
            {QStringLiteral("taskbar.islands"), TXT("Свои островки"),
             TXT("Островки, которые вы делаете сами: папка с описанием и, если нужно, сценарием на любом языке. Чужие не запускаются, пока вы не посмотрите, что внутри, и не разрешите."),
             TXT("свой остров островок сценарий скрипт программирование разработчик python powershell json")},
            {QStringLiteral("taskbar.trayNative"), TXT("Родные меню значков трея"),
             TXT("Клик по значку на острове «Трей» — то же действие, что в Windows, правый клик — меню самой программы. "
                 "Наше меню значка — по Shift + правый клик. Выключено — значки берутся из списка Windows, а клик открывает окно программы."),
             TXT("трей значки меню приложения правый клик родное контекстное область уведомлений")},
            {QStringLiteral("taskbar.tray"), TXT("Значки трея"),
             TXT("«За стрелкой» убирает значок за кнопку «›» (она видна, только когда там что-то есть). «Скрыт» прячет значок совсем: "
                 "вернуть его можно здесь или в меню острова «Трей». То же делает правый клик по значку на панели. "
                 "В списке — запущенные сейчас программы и те, чьё состояние вы выбрали."),
             TXT("трей значки область уведомлений свернуть скрыть полностью показывать стрелка шеврон приложения иконки") + QLatin1Char(' ') + TXT("значки возле часов")},
            {QStringLiteral("taskbar.trayOpen"), TXT("Что делает стрелка трея"),
             TXT("Где показать значки, спрятанные за стрелкой: на самой панели или в окошке рядом с ней. Окошко ничего не двигает, поэтому удобнее, когда места мало или панель стоит сбоку."),
             TXT("трей стрелка шеврон окошко раскрыть вверх скрытые спрятанные значки")},
            {QStringLiteral("taskbar.trayNewFold"), TXT("Новые значки сразу за стрелку"),
             TXT("Программа, которой ещё не было в трее, на панель сама не встаёт. Чтобы спрятать и нынешние, нажмите ниже «Убрать все за стрелку» и верните на остров только нужные."),
             TXT("трей по умолчанию скрывать прятать новые значки программы")},
            {QStringLiteral("taskbar.trayColor"), TXT("Цвет значков трея"),
             TXT("Монохром: значки одного тона с панелью. Или как в программе — в своих цветах."),
             TXT("трей значки монохром цвет цветные чёрно-белые область уведомлений")},
            {QStringLiteral("taskbar.privacyDot"), TXT("Значок микрофона и камеры"),
             TXT("Пока программа слушает микрофон или смотрит в камеру, на значке звука (или микрофона) горит оранжевый микрофон или камера. Наведите на значок — увидите, какая это программа."),
             TXT("приватность микрофон камера точка кто слушает использует индикатор")},
            {QStringLiteral("taskbar.clockWeather"), TXT("Погода в часах"),
             TXT("Рядом с датой — значок погоды и температура, по клику на часы — прогноз. Город задаётся в виджете «Погода». Обновляется раз в полчаса и при открытии часов, источник — open-meteo.com."),
             TXT("погода температура градусы часы дата")},
            {QStringLiteral("taskbar.zones"), TXT("Города в часах"),
             TXT("Время до шести городов прямо в часах. Список общий с виджетом «Часы и календарь» и элементом «Города»: добавили здесь — появится и там."),
             TXT("часы время город пояс мировое второе пхукет москва timezone")},
            {QStringLiteral("taskbar.notify"), TXT("Счётчик уведомлений у часов"),
             TXT("Тихий колокол с числом: сколько уведомлений ждёт в центре Windows. Клик открывает центр. Панель берёт только количество — тексты и отправителей не читает."),
             TXT("уведомления колокол счётчик число центр уведомлений часы непрочитанные")},
            {QStringLiteral("taskbar.timerTear"), TXT("Таймер: когда отцепляется"),
             TXT("Как далеко вверх увести мышь, чтобы таймер отделился от панели. Пока не дотянули, выбираются минуты."),
             TXT("таймер оторвать отцепить перетащить тянуть вверх предел расстояние минуты")},
            {QStringLiteral("taskbar.focusMin"), TXT("«Без лишнего»: сколько минут"),
             TXT("Средний клик по часам прячет всё, кроме программ и часов. Часы показывают, сколько осталось; повторный клик возвращает панель. Уведомления Windows это не отключает."),
             TXT("фокус помодоро таймер спрятать острова часы средний клик минуты сосредоточиться")},
            {QStringLiteral("taskbar.graphs"), TXT("Графики у метров"),
             TXT("Линия за последние полминуты вместо полоски: у «Монитора» и «Скорости интернета». Выключите, чтобы вернуть полоску и единицы скорости."),
             TXT("график линия история процессор видеокарта память сеть скорость монитор полоска")},
            {QStringLiteral("taskbar.lyrics"), TXT("Текст песни над музыкой"),
             TXT("Строки песни в такт музыке, над «Плеером» или капсулой. Название, исполнитель и длина трека уходят на сайт lrclib.net, оттуда приходит текст. Если текста нет, панелька не появляется."),
             TXT("текст песни слова караоке музыка плеер строки lyrics интернет")},
            {QStringLiteral("taskbar.lyricsLight"), TXT("Как светится текст песни"),
             TXT("По словам — если в тексте отмечено время каждого слова. Если нет, загорается вся строка."),
             TXT("текст песни слова строка подсветка караоке")},
            {QStringLiteral("taskbar.lyricsDelay"), TXT("Сдвиг текста песни"),
             TXT("Для всех песен сразу. Текст спешит — двигайте вправо: в беспроводных наушниках звук запаздывает."),
             TXT("текст песни спешит отстаёт задержка наушники bluetooth раньше позже синхронизация")},
            {QStringLiteral("taskbar.capsule"), TXT("Капсула"),
             TXT("Один остров для всего, что происходит: громкость, музыка, таймер, снимок экрана, наушники. Он сам меняет размер, соседи стоят на месте. Музыка появляется здесь, если на панели нет «Плеера». Нет места — событие покажет карточка сверху."),
             TXT("капсула остров событий громкость музыка таймер карточка динамический")},
            {QStringLiteral("taskbar.shotIsland"), TXT("Остров «Снимок экрана»"),
             TXT("После снимка на панели на 6 секунд появляется миниатюра: её можно перетащить в другую программу или открыть кликом. Перетащенный файл остаётся в папке «Изображения\\StartMenu»."),
             TXT("снимок экрана скриншот миниатюра временный остров буфер перетащить")},
            {QStringLiteral("taskbar.copyIsland"), TXT("Остров «Скопировано»"),
             TXT("Короткое подтверждение, что копирование удалось: только тип — текст, картинка или файлы. Исключение — скопированный цвет #RRGGBB: остров покажет его, а клик скопирует для Unreal. Остальное содержимое панель не хранит."),
             TXT("скопировано буфер обмена копирование временный остров цвет hex unreal")},
            {QStringLiteral("taskbar.capsIsland"), TXT("Остров «Caps Lock»"),
             TXT("Включили или выключили Caps Lock — на панели на 2 секунды появляется подсказка."),
             TXT("caps lock капс заглавные буквы клавиша временный остров")},
            {QStringLiteral("taskbar.colorIsland"), TXT("Остров с цветом"),
             TXT("Скопируйте цвет вида #RRGGBB — на панели появится его образец, а клик скопирует этот цвет для Unreal. Для этого панель смотрит только на короткий текст в буфере и ничего не хранит.") + QLatin1Char(' ')
                 + TXT("Работает и при выключенном «Скопировано»."),
             TXT("цвет hex unreal скопировать буфер обмена образец временный остров палитра")},
            {QStringLiteral("taskbar.palette"), TXT("Палитра из скопированного"),
             TXT("Скопировали два цвета вида #RRGGBB или больше — на панели появляется палитра дня: её можно забрать целиком, по одному цвету или файлом .ase. Стоит полчаса после последнего цвета; вчерашние цвета не хранятся."),
             TXT("палитра цвета hex unreal ase скопировать буфер обмена образцы остров")},
            {QStringLiteral("taskbar.return"), TXT("Вернуться к делу"),
             TXT("После перерыва от 10 минут, если вы открыли что-то другое, панель напомнит, в каком окне вы работали. Клик возвращает его. Заголовки окон никуда не записываются."),
             TXT("вернуться перерыв продолжить работа окно напомнить остров где остановился")},
            {QStringLiteral("taskbar.appIslands"), TXT("Острова для программ"),
             TXT("Панель меняется под программу: пока она впереди, слева от значков стоят выбранные для неё острова. Выбрать: правый клик по значку программы на панели → «Острова для этой программы»."),
             TXT("острова программа под программу видеопамять проект микрофон вывод звука правый клик")},
            {QStringLiteral("taskbar.meeting"), TXT("Следующая встреча"),
             TXT("За 10 минут до встречи на панели появится остров с кнопкой «Войти». Вставьте секретную ссылку календаря в формате iCal. В Google Календаре: Настройки → ваш календарь → «Закрытый адрес в формате iCal». Ссылка хранится зашифрованной на этом компьютере."),
             TXT("встреча календарь созвон ical ics google outlook zoom meet teams напомнить войти")},
            {QStringLiteral("taskbar.wait"), TXT("Остров «Ждёт вас»"),
             TXT("Один список того, что закончилось или ждёт ответа: готовый рендер, скачанный файл, Claude. Открыли строку — она ушла; пусто — острова нет."),
             TXT("ждёт вас дела список события готово рендер загрузка claude уведомления остров")},
            {QStringLiteral("taskbar.attention"), TXT("Привлекать внимание"),
             TXT("Как напоминание даёт о себе знать. Заметно: капля из часов, мигающий островок и пульсирующая точка «Ждёт вас». Спокойно: островок один раз мягко светлеет. Выкл.: без движения. На звук не влияет."),
             TXT("напоминание внимание мигание пульс капля анимация календарь дела заметно спокойно выключить")},
            {QStringLiteral("taskbar.downloads"), TXT("Остров загрузки"),
             TXT("Пока файл качается в папку «Загрузки», видно, сколько скачано и с какой скоростью. Готовый файл можно утащить мышью прямо из острова. Загрузки короче 3 секунд и в другие папки не показываются."),
             TXT("загрузка скачивание браузер chrome edge firefox скорость файл остров")},
            {QStringLiteral("taskbar.edge"), TXT("Живая кромка"),
             TXT("Тонкая линия по верху панели показывает, сколько прошло у таймера или рендера. Если идут оба, линия показывает таймер."),
             TXT("кромка линия прогресс таймер помодоро рендер верх панели")},
            {QStringLiteral("taskbar.shelf"), TXT("Полка на панели"),
             TXT("Понесите файл к панели — появится остров «Положить сюда». Файлы лежат на полке ссылками и никуда не перемещаются; полка общая с виджетом «Полка файлов». Клик по острову — действия: другой формат, сжать до 8 МБ, ZIP, путь; исходный файл не меняется."),
             TXT("полка файлы перетащить перетаскивание положить сюда временный остров")},
            {QStringLiteral("taskbar.progress"), TXT("Прогресс на значках"),
             TXT("Линия под значком показывает, сколько готово: загрузка, копирование, рендер. Пауза и ошибка — цветом сигнала. Уже открытые программы могут появиться после своего перезапуска."),
             TXT("прогресс загрузка скачивание копирование рендер полоса значок программа док")},
            {QStringLiteral("taskbar.badges"), TXT("Бейджи программ"),
             TXT("Метка, которую программа ставит на свою кнопку: число сообщений, состояние. У программ из Microsoft Store Windows её другим не отдаёт."),
             TXT("бейдж бейджи метка число сообщений непрочитанные значок программа док")},
            {QStringLiteral("taskbar.numbers"), TXT("Win+цифра открывает программы панели"),
             TXT("Win+1…9 и 0 показывают программы по порядку на нашей панели, Win+Shift+цифра открывает ещё одно окно. Если подержать Win, под значками появятся номера. В играх на весь экран не работает."),
             TXT("win цифра номер сочетание клавиши горячие программа док значок")},
            {QStringLiteral("taskbar.middleClose"), TXT("Средний клик по значку программы"),
             TXT("Нажатие на колесо мыши. «Закрыть окно»: если окон несколько, появятся карточки, и лишнее можно закрыть на них."),
             TXT("средний клик колесо кнопка мыши закрыть новое окно значок программа док")},
            {QStringLiteral("taskbar.appVolume"), TXT("Громкость колесом над значком"),
             TXT("Колесо мыши над значком программы меняет её громкость: шаг 5%, с Ctrl — 1%. Ctrl и клик — без звука и обратно. Действует, если у программы есть звук; у браузера уровень один на все вкладки."),
             TXT("громкость громче тише колесо значок программа звук без звука микшер приложение док ctrl")},
            {QStringLiteral("taskbar.ink"), TXT("Эффект при наведении на островки"),
             TXT("Временный островок, таймер, города или заметки под курсором становятся чуть крупнее и светлыми, а текст меняет цвет на противоположный"),
             TXT("наведение эффект подсветка островок таймер инверсия заливка курсор hover")},
            {QStringLiteral("taskbar.mode"), TXT("Раскладка панели"),
             TXT("Острова по краям; все острова вместе по центру, без пустоты по бокам; или сплошная подложка на всю ширину, на которой острова остаются отдельными.") + QLatin1Char(' ') + TXT("Подложка есть только у вида «Острова»."),
             TXT("раскладка режим острова подложка полоса центр края пустота единая строка")},
            {QStringLiteral("taskbar.ambient"), TXT("Подсветка на панели"),
             TXT("Пока играет музыка, от острова плеера по полосе панели мягко расходится свет в цветах обложки и медленно «дышит». "
                 "Видна, когда панель резервирует место на экране или включена сплошная подложка."),
             TXT("плеер музыка подсветка свечение градиент дыхание обложка полоса цвет")},
            {QStringLiteral("taskbar.ambientLevel"), TXT("Сила подсветки на панели"),
             TXT("Насколько заметен свет от плеера на полосе панели."),
             TXT("насыщенность яркость подсветка плеер свечение")},
            {QStringLiteral("taskbar.soundExpand"), TXT("Раскрывать остров звука"),
             TXT("Стрелка у значка звука или протягивание значка вправо открывает рядом быстрые кнопки: Wi-Fi, Bluetooth, режим полёта и другие. "
                 "Остров сворачивается сам, если 5 секунд не наводить на него мышь."),
             TXT("звук громкость остров раскрыть быстрые кнопки wi-fi bluetooth режим полёта микрофон устройство вывода")},
            {QStringLiteral("taskbar.soundButtons"), TXT("Быстрые кнопки острова звука"),
             TXT("Какие кнопки показывать в раскрытом острове. Хотя бы одна остаётся."),
             TXT("кнопки остров звука wi-fi wifi bluetooth режим полёта не беспокоить микрофон устройство вывода")},
            {QStringLiteral("taskbar.claude"), TXT("Claude ждёт ответа"),
             TXT("Точка на значке Claude — нужен ваш ответ, бегущая линия под ним — работает. По наведению — список сессий Claude Code: проект и состояние."),
             TXT("claude code клод хуки hooks ждёт ответа разрешение сессии агент точка сигнал подключить отключить")},
            {QStringLiteral("taskbar.render"), TXT("Сторож рендера"),
             TXT("Остров у дока, пока идёт рендер: сколько прошло и осталось, потом «Рендер готов». Видит очереди Media Encoder и Unreal (Movie Render Queue), aerender и Blender из командной строки. Очередь в окне After Effects видна без процентов: программа их не сообщает."),
             TXT("рендер сторож after effects aerender media encoder unreal movie render queue blender прогресс готово остров")},
            {QStringLiteral("taskbar.renderSleep"), TXT("Сон после рендера"),
             TXT("Когда рендер точно закончился без ошибок и других нет, через 60 секунд компьютер уснёт. Отсчёт виден на острове, там же «Отменить». Для одного рендера — кнопка с луной на острове."),
             TXT("сон после рендера усыпить спящий режим выключить компьютер ночь отсчёт")},
            {QStringLiteral("taskbar.gameBar"), TXT("Панель в игре на весь экран"),
             TXT("Игра или фильм на весь экран закрывают панель. Показывать ли её, пока открыто меню «Пуск»."),
             TXT("игра полный экран полноэкранный фильм видео панель поверх меню пуск")},
            {QStringLiteral("taskbar.gameItems"), TXT("Что оставить на панели в игре"),
             TXT("Только звук, плеер и часы или вся панель."),
             TXT("игра полный экран звук плеер часы острова")},
            {QStringLiteral("taskbar.calWeeks"), TXT("Номера недель в календаре"),
             TXT("Календарь, который открывается по клику на часы, показывает слева от дней номер недели в году."),
             TXT("календарь часы номера недель неделя дата")},
        };
    }

    // Редактор элементов панели задач: сверху включённые (по порядку на панели), ниже — выключенные виды
    class TaskbarEditor : public QWidget
    {
    public:
        std::function<void()> onEdited;
        std::function<void(const QString&)> onOpenWidget;   // единые виджеты: перейти к их настройкам в разделе «Виджеты»

        TaskbarEditor()
        {
            auto* root = new QVBoxLayout(this);
            root->setContentsMargins(0, 0, 0, 0);
            root->setSpacing(6);
            m_list = new QVBoxLayout;
            m_list->setContentsMargins(0, 0, 0, 0);
            m_list->setSpacing(2);
            root->addLayout(m_list);

            auto* hint = new QLabel(TXT("Потяните строку, чтобы поменять порядок. Элементы можно двигать и прямо на панели; правый клик по ней — «Добавить»"));
            hint->setObjectName(QStringLiteral("sub"));
            hint->setFont(SetUi::font(SetUi::Font::Small));
            hint->setWordWrap(true);
            root->addWidget(hint);

            auto* bar = new QHBoxLayout;
            auto* reset = actionButton(TXT("Сбросить к стандартным"));
            bar->addWidget(reset);
            bar->addStretch(1);
            root->addLayout(bar);
            connect(reset, &QPushButton::clicked, this, [this] {
                Settings& s = Settings::get();
                s.taskbarItems = Taskbar::defaults();
                s.taskbarItemsSet = false;
                reload();
                if (onEdited)
                    onEdited();
            });
            reload();
        }

        void reload()
        {
            const Settings& s = Settings::get();
            m_items = Taskbar::sanitize(s.taskbarItems, s.taskbarItemsSet);
            m_zones = s.taskbarCities && !s.clockZones.isEmpty();
            rebuild();
        }

        // Состав могли изменить в разделе «Виджеты» («Где показывать») — подтянуть, только если он отличается
        void reloadIfChanged()
        {
            const Settings& s = Settings::get();
            const bool zones = s.taskbarCities && !s.clockZones.isEmpty();
            if (Taskbar::sanitize(s.taskbarItems, s.taskbarItemsSet) != m_items || zones != m_zones) // места тоже: иначе щелчок вернёт прежние
                reload();
        }

    private:
        static QToolButton* flat(const QString& text, const QString& tip)
        {
            auto* b = new QToolButton;
            b->setObjectName(QStringLiteral("flat"));
            b->setText(text);
            b->setToolTip(tip);
            b->setCursor(Qt::PointingHandCursor);
            return b;
        }

        QWidget* makeRow(const Taskbar::Kind& k, int index) // index < 0 — вид сейчас выключен
        {
            const bool on = index >= 0;
            constexpr int Grip = 24; // место под точки; у выключенных пустое, чтобы переключатели стояли в столбик
            QWidget* row = nullptr;
            if (on)
            {
                auto* drag = new DragRow(k.title, 6, Grip - 6);
                drag->onMoved = [this](int from, int to) {
                    m_items.move(from, to);
                    commit();
                };
                row = drag;
            }
            else
                row = new QWidget;
            auto* h = new QHBoxLayout(row);
            h->setContentsMargins(Grip, 3, 8, 3);
            h->setSpacing(6);

            auto* t = new Toggle;
            t->setStateText(false);
            t->setChecked(on);
            t->setToolTip(TXT("Показывать на панели"));
            t->setAccessibleName(TXT("Показывать на панели: %1").arg(k.title));
            h->addWidget(t);

            auto* name = new QLabel(k.title);
            name->setFont(SetUi::font(SetUi::Font::Body));
            // Города уже видны в самих часах: выключатель — только про отдельный островок
            const bool inClock = !on && k.id == QLatin1String("zones") && m_zones
                                 && std::any_of(m_items.cbegin(), m_items.cend(), [](const TaskbarItem& it) { return it.widgetId == QLatin1String("clock"); });
            if (inClock)
            {
                auto* sub = new QLabel(TXT("Сейчас города — внутри часов. Включите, чтобы вынести их отдельно."));
                sub->setFont(SetUi::font(SetUi::Font::RowDesc));
                sub->setObjectName(QStringLiteral("hint"));
                sub->setWordWrap(true);
                auto* two = new QVBoxLayout;
                two->setSpacing(1);
                two->addWidget(name);
                two->addWidget(sub);
                h->addLayout(two, 1);
            }
            else
                h->addWidget(name, 1);

            // Монитор, Лимиты ИИ, Плеер, Микрофон — один виджет с одной настройкой: ссылка на раздел «Виджеты»
            if (const WidgetCatalog::Entry* we = WidgetCatalog::byKind(k.id); we && onOpenWidget)
            {
                auto* open = flat(TXT("Настройки виджета…"), TXT("Показатели, сервисы и места показа этого виджета настраиваются в разделе «Виджеты»"));
                open->setObjectName(QStringLiteral("link"));   // обычным цветом: серый читался как недоступный
                open->setAccessibleName(TXT("Настройки виджета…") + QStringLiteral(": ") + k.title);
                h->addWidget(open);
                const QString rowId = QStringLiteral("widgets.") + we->menuId;
                connect(open, &QToolButton::clicked, this, [this, rowId] { onOpenWidget(rowId); });
            }

            if (on && k.maxSpan > k.minSpan)
            {
                const bool trayKind = k.id == QLatin1String("tray"); // у «Трея» число — сколько значков показывать (0 — все)
                const QList<int> choices = Taskbar::spanChoices(k, m_items[index].span);
                QStringList opts;
                for (const int w : choices)
                    opts << (trayKind ? (w == 0 ? TXT("Все значки") : TXT("до %1 знач.").arg(w))
                                      : w == 1 ? TXT("1 ячейка") : w < 5 ? TXT("%1 ячейки").arg(w) : TXT("%1 ячеек").arg(w));
                QComboBox* box = comboBox(opts);
                box->setToolTip(trayKind ? TXT("Сколько значков показывать (остальные — в меню «Скрытые значки»)") : TXT("Ширина элемента"));
                box->setAccessibleName(TXT("Ширина элемента: %1").arg(k.title));
                box->setCurrentIndex(qMax(0, int(choices.indexOf(m_items[index].span))));
                h->addWidget(box);
                connect(box, &QComboBox::activated, this, [this, index, choices](int i) {
                    if (i < 0 || i >= choices.size())
                        return;
                    m_items[index].span = choices[i];
                    commit();
                });
            }
            connect(t, &QAbstractButton::toggled, this, [this, index, k](bool checked) {
                if (checked)
                    m_items.append({Taskbar::newInstanceId(m_items, k.id), k.id, k.defSpan});
                else if (index >= 0 && index < m_items.size())
                    Taskbar::removeAt(m_items, index);
                commit();
            });
            return row;
        }

        void rebuild()
        {
            while (QLayoutItem* it = m_list->takeAt(0))
            {
                if (QWidget* w = it->widget())
                {
                    w->hide();
                    w->deleteLater();
                }
                delete it;
            }
            QSet<QString> used;
            for (int i = 0; i < m_items.size(); ++i)
            {
                used.insert(m_items[i].widgetId);
                if (const Taskbar::Kind* k = Taskbar::kind(m_items[i].widgetId))
                {
                    QWidget* row = makeRow(*k, i);
                    m_list->addWidget(row);
                    row->show(); // сразу: иначе после броска строка на кадр пропадает
                }
            }
            auto* rest = new QWidget;
            auto* rv = new QVBoxLayout(rest);
            rv->setContentsMargins(0, 0, 0, 0);
            rv->setSpacing(2);
            for (const Taskbar::Kind& k : Taskbar::kinds())
                if (!used.contains(k.id))
                    rv->addWidget(makeRow(k, -1));
            const int off = rv->count();
            if (!off)
            {
                delete rest;
                return;
            }
            const auto label = [off](bool open) {
                return (open ? QStringLiteral("▾  ") : QStringLiteral("▸  ")) + TXT("Ещё элементы (%1)").arg(off);
            };
            auto* more = actionButton(label(m_more));
            more->setCheckable(true);
            more->setChecked(m_more);
            m_list->addWidget(more, 0, Qt::AlignLeft);
            m_list->addWidget(rest);
            rest->setVisible(m_more);
            connect(more, &QPushButton::toggled, this, [this, more, rest, label](bool open) {
                m_more = open;
                more->setText(label(open));
                rest->setVisible(open);
                for (QWidget* w = parentWidget(); w; w = w->parentWidget())
                    if (auto* page = qobject_cast<SettingsPage*>(w))
                        return page->refit();
            });
        }

        void commit()
        {
            Settings& s = Settings::get();
            s.taskbarItems = Taskbar::sanitize(m_items, true);
            s.taskbarItemsSet = true;
            m_items = s.taskbarItems;
            rebuild();
            if (onEdited)
                onEdited();
        }

        QVBoxLayout* m_list = nullptr;
        QList<TaskbarItem> m_items;
        bool m_zones = false; // выбраны города для панели
        bool m_more = false; // раскрыт список выключенных
    };

    // Трёхпозиционный селектор состояния значка: «На острове | За стрелкой | Скрыт». Выбранный сегмент залит акцентом.
    class TraySeg : public QWidget
    {
    public:
        std::function<void(int)> onPick;   // 0 — на острове, 1 — за стрелкой, 2 — скрыт полностью

        explicit TraySeg(int state) : m_state(state)
        {
            setCursor(Qt::PointingHandCursor);
            setFocusPolicy(Qt::TabFocus);
            setMouseTracking(true);
            setFont(SetUi::font(SetUi::Font::Small));
            m_labels = {TXT("На острове"), TXT("За стрелкой"), TXT("Скрыт")};
        }
        QSize sizeHint() const override { return {segW() * 3 + 6, 30}; }
        QSize minimumSizeHint() const override { return sizeHint(); }

    protected:
        void paintEvent(QPaintEvent*) override
        {
            const SetUi::Palette& p = SetUi::pal();
            QPainter g(this);
            g.setRenderHint(QPainter::Antialiasing);
            const bool en = isEnabled();
            const QRectF all = QRectF(rect()).adjusted(2.5, 2.5, -2.5, -2.5); // вокруг — место под кольцо фокуса
            const qreal rad = 6;
            g.setPen(QPen(p.controlBorder, 1));
            g.setBrush(p.control);
            g.drawRoundedRect(all, rad, rad);
            g.setFont(font());
            const int w = segW();
            for (int i = 0; i < 3; ++i)
            {
                const QRectF seg(3 + i * w, 3, w, height() - 6);
                const bool sel = i == m_state;
                if (sel)
                {
                    g.setPen(Qt::NoPen);
                    g.setBrush(en ? p.accentFill : p.disabledText);
                    g.drawRoundedRect(seg.adjusted(1, 1, -1, -1), rad - 1, rad - 1);
                }
                else if (i == m_hover && en)
                {
                    g.setPen(Qt::NoPen);
                    g.setBrush(p.controlHover);
                    g.drawRoundedRect(seg.adjusted(1, 1, -1, -1), rad - 1, rad - 1);
                }
                g.setPen(sel ? p.onAccent : (en ? p.text : p.disabledText));
                g.drawText(seg, Qt::AlignCenter, m_labels[i]);
            }
            if (hasFocus())
                SetUi::drawFocusRing(g, all, rad);
        }
        void mouseMoveEvent(QMouseEvent* e) override { setHover(segAt(e->position().toPoint().x())); }
        void leaveEvent(QEvent*) override { setHover(-1); }
        void mousePressEvent(QMouseEvent* e) override
        {
            if (e->button() == Qt::LeftButton)
                pick(segAt(e->position().toPoint().x()));
        }
        void keyPressEvent(QKeyEvent* e) override
        {
            if (e->key() == Qt::Key_Left)
                pick(qMax(0, m_state - 1));
            else if (e->key() == Qt::Key_Right)
                pick(qMin(2, m_state + 1));
            else
                QWidget::keyPressEvent(e);
        }

    private:
        int segW() const
        {
            const QFontMetrics fm(font());
            int w = 0;
            for (const QString& t : m_labels)
                w = qMax(w, fm.horizontalAdvance(t));
            return w + 22;   // все сегменты одной ширины
        }
        int segAt(int x) const { return qBound(0, (x - 3) / qMax(1, segW()), 2); }
        void setHover(int i)
        {
            if (i != m_hover)
            {
                m_hover = i;
                update();
            }
        }
        void pick(int i)
        {
            if (i == m_state)
                return;
            m_state = i;
            update();
            if (onPick)
                onPick(i);
        }

        int m_state = 0, m_hover = -1;
        QStringList m_labels;
    };

    // Редактор «Трей: какие значки показывать»: запущенные и запомненные приложения; у каждого — «На острове / За стрелкой / Скрыт».
    // За стрелкой (Settings::taskbarTrayHidden): значок прячется за шевроном. Скрыт (Settings::taskbarTrayGone): нет нигде в панели,
    // но остаётся в этом списке, чтобы его можно было вернуть.
    class TrayIconsEditor : public QWidget
    {
    public:
        std::function<void()> onEdited;

        TrayIconsEditor()
        {
            auto* root = new QVBoxLayout(this);
            root->setContentsMargins(0, 0, 0, 0);
            root->setSpacing(6);
            m_list = new QVBoxLayout;
            m_list->setContentsMargins(0, 0, 0, 0);
            m_list->setSpacing(2);
            root->addLayout(m_list);

            auto* bar = new QGridLayout; // две строки: в узком окне и на длинных языках три кнопки в ряд не помещаются
            m_showAll = actionButton(TXT("Показать все"));
            m_foldAll = actionButton(TXT("Убрать все за стрелку"));
            m_restore = actionButton(TXT("Вернуть скрытые"));
            m_showAll->setToolTip(TXT("Значки за стрелкой снова на острове. Скрытые не меняются"));
            m_foldAll->setToolTip(TXT("Все значки, кроме скрытых, уходят за стрелку «›»"));
            m_restore->setToolTip(TXT("Скрытые значки возвращаются на остров"));
            bar->addWidget(m_showAll, 0, 0);
            bar->addWidget(m_foldAll, 0, 1);
            bar->addWidget(m_restore, 1, 0);
            bar->setColumnStretch(2, 1);
            root->addLayout(bar);
            // Списки трея пишет только Settings::editTray (прямо в файл): полный save() окна их из памяти не переносит
            connect(m_showAll, &QPushButton::clicked, this, [this] {
                Settings::editTray([](Settings& st) { st.taskbarTrayHidden.clear(); }, false);
                reload();
                if (onEdited)
                    onEdited();
            });
            connect(m_foldAll, &QPushButton::clicked, this, [this] {
                const QStringList keys = m_keys;
                Settings::editTray([&keys](Settings& st) {
                    for (const QString& k : keys)
                        if (!st.taskbarTrayGone.contains(k) && !st.taskbarTrayHidden.contains(k))
                            st.taskbarTrayHidden.append(k);
                }, false);
                reload();
                if (onEdited)
                    onEdited();
            });
            connect(m_restore, &QPushButton::clicked, this, [this] {
                Settings::editTray([](Settings& st) { st.taskbarTrayGone.clear(); }, false);
                reload();
                if (onEdited)
                    onEdited();
            });
            reload();
        }

        // Запущенные сейчас приложения плюс те, чьё состояние выбрано (за стрелкой, скрыт), но они не запущены
        void reload()
        {
            struct Entry
            {
                QString key, name, exe;
                QPixmap icon;
                bool running = false;
            };
            QList<Entry> list;
            {
                Settings probe = Settings::get(); // пишем, только если есть что убрать
                probe.tidyTray({});
                if (probe.taskbarTrayKnown != Settings::get().taskbarTrayKnown || probe.taskbarTrayHidden != Settings::get().taskbarTrayHidden || probe.taskbarTrayGone != Settings::get().taskbarTrayGone)
                    Settings::editTray([](Settings& st) { st.tidyTray({}); }, false);
            }
            const Settings& s = Settings::get();
            const qreal dpr = devicePixelRatioF();
            QSet<QString> have;
            for (const TrayApp& a : readTrayApps(qRound(18 * dpr), s.taskbarTrayAll, false))
            {
                Entry e{a.key(), a.name(), QFileInfo(a.exe).fileName(), a.icon, a.running};
                e.icon.setDevicePixelRatio(dpr);
                list.append(e);
                have.insert(e.key);
            }
            // Не запущенные, но со своим состоянием: иначе скрытый значок нельзя было бы вернуть
            QFileIconProvider icons;
            for (const QString& k : s.taskbarTrayGone + s.taskbarTrayHidden)
            {
                if (have.contains(k) || Settings::trayFileGone(k)) // обновление ещё не запускали: выбор помним, строку не показываем
                    continue;
                have.insert(k);
                QString name = QFileInfo(k).completeBaseName();
                for (const QString& known : s.taskbarTrayKnown)
                    if (Settings::trayEntryKey(known) == k)
                    {
                        name = Settings::trayEntryName(known);
                        break;
                    }
                QPixmap pm;
                if (QFileInfo::exists(k))
                    pm = icons.icon(QFileInfo(k)).pixmap(18, 18);
                if (pm.isNull())
                    pm = letterTile(name, dpr);
                list.append(Entry{k, name, QFileInfo(k).fileName(), pm, false});
            }
            std::stable_sort(list.begin(), list.end(), [](const Entry& a, const Entry& b) {
                if (a.running != b.running)
                    return a.running;
                return QString::localeAwareCompare(a.name, b.name) < 0;
            });

            while (QLayoutItem* it = m_list->takeAt(0))
            {
                if (QWidget* w = it->widget())
                {
                    w->hide();
                    w->deleteLater();
                }
                delete it;
            }
            m_keys.clear();
            for (const Entry& e : list)
            {
                m_keys.append(e.key);
                m_list->addWidget(makeRow(e.key, e.name, e.exe, e.icon, e.running));
            }
            if (list.isEmpty())
            {
                auto* hint = new QLabel(TXT("Значки появятся здесь, когда программы со значком в трее будут запущены"));
                hint->setObjectName(QStringLiteral("sub"));
                hint->setFont(SetUi::font(SetUi::Font::Small));
                hint->setWordWrap(true);
                m_list->addWidget(hint);
            }
            updateButtons();
        }

    private:
        // Заглушка вместо значка у не запущенного приложения: квадрат с первой буквой
        static QPixmap letterTile(const QString& name, qreal dpr)
        {
            QPixmap pm(qRound(18 * dpr), qRound(18 * dpr));
            pm.fill(Qt::transparent);
            QPainter g(&pm);
            g.setRenderHint(QPainter::Antialiasing);
            g.scale(dpr, dpr);
            g.setPen(Qt::NoPen);
            g.setBrush(SetUi::alpha(SetUi::pal().subText, 90));
            g.drawRoundedRect(QRectF(0, 0, 18, 18), 4, 4);
            g.setPen(SetUi::pal().text);
            QFont f = SetUi::font(SetUi::Font::Small);
            f.setBold(true);
            g.setFont(f);
            g.drawText(QRectF(0, 0, 18, 18), Qt::AlignCenter, name.left(1).toUpper());
            pm.setDevicePixelRatio(dpr);
            return pm;
        }

        void updateButtons()
        {
            const Settings& s = Settings::get();
            m_showAll->setEnabled(!s.taskbarTrayHidden.isEmpty());
            m_foldAll->setEnabled(std::any_of(m_keys.cbegin(), m_keys.cend(), [&s](const QString& k) { return s.trayState(k) == Settings::TrayState::Shown; }));
            m_restore->setEnabled(!s.taskbarTrayGone.isEmpty());
        }

        QWidget* makeRow(const QString& key, const QString& name, const QString& exe, const QPixmap& icon, bool running)
        {
            auto* row = new QWidget;
            auto* h = new QHBoxLayout(row);
            h->setContentsMargins(0, 2, 0, 2);
            h->setSpacing(8);
            const Settings::TrayState st = Settings::get().trayState(key);

            auto* pic = new QLabel;
            pic->setFixedSize(18, 18);
            if (!icon.isNull())
                pic->setPixmap(icon);
            h->addWidget(pic);

            auto* label = new QLabel(name);
            label->setFont(SetUi::font(SetUi::Font::Body));
            label->setMinimumWidth(1); // длинное имя обрежется, а не растянет окно
            label->setToolTip(name);
            label->setEnabled(st != Settings::TrayState::Gone && (running || st == Settings::TrayState::Shown)); // скрытый полностью — тусклый
            h->addWidget(label, 1);
            if (!exe.isEmpty() && exe.compare(name, Qt::CaseInsensitive) != 0)
            {
                auto* sub = new QLabel(exe);
                sub->setObjectName(QStringLiteral("sub"));
                sub->setFont(SetUi::font(SetUi::Font::Small));
                sub->setMinimumWidth(1);
                h->addWidget(sub);
            }
            if (!running)
            {
                auto* off = new QLabel(TXT("не запущен"));
                off->setObjectName(QStringLiteral("sub"));
                off->setFont(SetUi::font(SetUi::Font::Small));
                h->addWidget(off);
                auto* forget = new QToolButton;
                forget->setText(QStringLiteral("×"));
                forget->setObjectName(QStringLiteral("flat")); // без рамки: строка такая же, как у запущенных
                forget->setCursor(Qt::PointingHandCursor);
                forget->setToolTip(TXT("Убрать из списка"));
                forget->setAccessibleName(TXT("Убрать из списка") + QStringLiteral(": ") + name);
                h->addWidget(forget);
                connect(forget, &QToolButton::clicked, this, [this, key] {
                    Settings::editTray([&key](Settings& stg) {
                        stg.setTrayState(key, Settings::TrayState::Shown);
                        stg.taskbarTrayKnown.removeIf([&key](const QString& e) { return Settings::trayEntryKey(e) == key; });
                    }, false);
                    QTimer::singleShot(0, this, [this] { // строка с этой кнопкой сейчас исчезнет
                        reload();
                        if (onEdited)
                            onEdited();
                    });
                });
            }
            auto* seg = new TraySeg(static_cast<int>(st));
            seg->setToolTip(TXT("На острове — значок виден. За стрелкой — прячется за кнопку «›». Скрыт — нигде в панели, вернуть можно здесь или в меню острова «Трей»"));
            seg->setAccessibleName(TXT("Где показывать значок: %1").arg(name));
            h->addWidget(seg);
            seg->onPick = [this, key, label, running](int to) {
                const auto state = static_cast<Settings::TrayState>(to);
                Settings::editTray([&key, state](Settings& stg) { stg.setTrayState(key, state); }, false);
                label->setEnabled(state != Settings::TrayState::Gone && (running || state == Settings::TrayState::Shown));
                updateButtons();
                if (onEdited)
                    onEdited();
            };
            return row;
        }

        QVBoxLayout* m_list = nullptr;
        QPushButton* m_showAll = nullptr;
        QPushButton* m_foldAll = nullptr;
        QPushButton* m_restore = nullptr;
        QStringList m_keys;
    };

    // Доступ к счётчику уведомлений: строка видна, только если Windows его не дала. Спрашиваем лишь по нажатию кнопки
    // Ссылка на календарь: поле, проверка по сети и итог под ним. Сама ссылка после сохранения не показывается
    class CalendarLink : public QWidget
    {
    public:
        explicit CalendarLink(SettingsContext& ctx)
        {
            auto* v = new QVBoxLayout(this);
            v->setContentsMargins(0, 4, 0, 0);
            v->setSpacing(6);
            auto* h = new QHBoxLayout;
            h->setSpacing(10);
            m_edit = new QLineEdit;
            m_edit->setPlaceholderText(QStringLiteral("https://…/basic.ics"));
            m_edit->setAccessibleName(TXT("Ссылка на календарь"));
            m_edit->setObjectName(QStringLiteral("calendarLink")); // окно не даёт ей пропасть при закрытии
            h->addWidget(m_edit, 1);
            m_btn = new QPushButton;
            h->addWidget(m_btn);
            v->addLayout(h);
            m_note = new QLabel;
            m_note->setObjectName(QStringLiteral("sub"));
            m_note->setProperty("calendarNote", true);
            m_note->setFont(SetUi::font(SetUi::Font::Small));
            m_note->setWordWrap(true);
            v->addWidget(m_note);
            SettingsContext* c = &ctx;
            connect(m_btn, &QPushButton::clicked, this, [this, c] {
                if (Settings::get().calendarLink.isEmpty())
                    connectTo(c);
                else
                {
                    Settings::get().calendarLink.clear();
                    ++m_serial;
                    show(QString());
                    c->changed();
                }
            });
            connect(m_edit, &QLineEdit::returnPressed, this, [this, c] { connectTo(c); });
            ctx.onRefresh(this, [this] { show(QString()); });
            show(QString());
        }

    private:
        void connectTo(SettingsContext* c)
        {
            const QString link = m_edit->text().trimmed();
            if (link.isEmpty() || !m_btn->isEnabled())
                return;
            if (CalendarFeed::normalize(link).isEmpty())
            {
                show(CalendarFeed::errorText(CalendarFeed::Error::BadLink));
                return;
            }
            m_btn->setEnabled(false);
            m_edit->setEnabled(false);
            m_note->setText(TXT("Проверяю…"));
            m_note->show();
            const QDateTime now = QDateTime::currentDateTime();
            SysControl::runAsync<CalendarFeed::Result>(this, [link, now] { return CalendarFeed::fetch(link, now, now.addDays(7)); }, [this, c, link, serial = ++m_serial](CalendarFeed::Result r) {
                if (serial != m_serial)
                    return;
                if (r.error == CalendarFeed::Error::None)
                {
                    Settings::get().calendarLink = CalendarFeed::seal(link);
                    m_edit->clear();
                    c->changed();
                }
                show(r.error == CalendarFeed::Error::None ? TXT("Подключено. Встреч на ближайшие 7 дней: %1").arg(r.meetings.size()) : CalendarFeed::errorText(r.error));
            });
        }
        void show(const QString& note)
        {
            const bool on = !Settings::get().calendarLink.isEmpty();
            m_edit->setVisible(!on);
            m_edit->setEnabled(true);
            m_btn->setEnabled(true);
            m_btn->setText(on ? TXT("Отключить календарь") : TXT("Подключить"));
            m_note->setText(!note.isEmpty() ? note : on ? TXT("Календарь подключён") : QString());
            m_note->setVisible(!m_note->text().isEmpty());
        }

        QLineEdit* m_edit = nullptr;
        QPushButton* m_btn = nullptr;
        QLabel* m_note = nullptr;
        int m_serial = 0;
    };

    class NotifyAccess : public QWidget
    {
    public:
        NotifyAccess()
        {
            auto* h = new QHBoxLayout(this);
            h->setContentsMargins(0, 4, 0, 0);
            h->setSpacing(10);
            m_text = new QLabel;
            m_text->setObjectName(QStringLiteral("sub"));
            m_text->setFont(SetUi::font(SetUi::Font::Small));
            m_text->setWordWrap(true);
            h->addWidget(m_text, 1);
            m_btn = new QPushButton;
            h->addWidget(m_btn);
            connect(m_btn, &QPushButton::clicked, this, [this] {
                if (m_access == Notifications::Access::Unspecified)
                    Notifications::request(this, [this](Notifications::Access a) { apply(a); });
                else
                    WinShell::open(QStringLiteral("ms-settings:privacy-notifications"));
            });
            hide();
            SysControl::runAsync<Notifications::Access>(this, [] { return Notifications::access(); }, [this](Notifications::Access a) { apply(a); });
        }

    private:
        void apply(Notifications::Access a)
        {
            m_access = a;
            const bool ask = a == Notifications::Access::Unspecified;
            m_text->setText(ask ? TXT("Windows ещё не спрашивала, можно ли StartMenu видеть уведомления. Без разрешения счётчик не показывается.")
                                : TXT("Windows не разрешает программам видеть уведомления, поэтому счётчика нет. Включить: Параметры → Конфиденциальность и защита → Уведомления."));
            m_btn->setText(ask ? TXT("Разрешить…") : TXT("Открыть параметры"));
            setVisible(ask || a == Notifications::Access::Denied);
        }

        QLabel* m_text = nullptr;
        QPushButton* m_btn = nullptr;
        Notifications::Access m_access = Notifications::Access::Unknown;
    };

    // Подключение хуков Claude Code. Пишем в чужой файл только по нажатию, а что именно — сказано рядом с кнопкой
    class ClaudeLink : public QWidget
    {
    public:
        ClaudeLink()
        {
            auto* v = new QVBoxLayout(this);
            v->setContentsMargins(0, 4, 0, 0);
            v->setSpacing(8);
            m_text = new QLabel;
            m_text->setObjectName(QStringLiteral("sub"));
            m_text->setFont(SetUi::font(SetUi::Font::Small));
            m_text->setWordWrap(true);
            m_text->setTextInteractionFlags(Qt::TextSelectableByMouse);
            v->addWidget(m_text);
            auto* h = new QHBoxLayout;
            h->setSpacing(10);
            m_btn = actionButton(QString());
            m_off = actionButton(TXT("Отключить"));
            h->addWidget(m_btn);
            h->addWidget(m_off);
            m_state = new QLabel;
            m_state->setFont(SetUi::font(SetUi::Font::Small));
            m_state->setWordWrap(true);
            h->addWidget(m_state, 1);
            v->addLayout(h);
            connect(m_btn, &QPushButton::clicked, this, [this] { act(true); });
            connect(m_off, &QPushButton::clicked, this, [this] { act(false); });
            refresh();
        }

        void refresh(const QString& note = QString())
        {
            using ClaudeHooks::State;
            const State s = ClaudeHooks::state();
            const QString file = QDir::toNativeSeparators(ClaudeHooks::settingsPath()), dir = QDir::toNativeSeparators(ClaudeHooks::stateDir());
            m_text->setText(TXT("«Подключить» допишет в настройки Claude Code несколько строк, чтобы он сообщал панели, когда работает и когда ждёт ответа. Ваши настройки останутся, рядом сохранится их копия. Тексты запросов и ответов не записываются. «Отключить» уберёт только эти строки."));
            m_text->setToolTip(TXT("Настройки: %1").arg(file) + QLatin1Char('\n') + TXT("Состояние: %1").arg(dir));
            const bool have = s == State::On || s == State::Outdated || s == State::Blocked;
            m_btn->setText(s == State::Outdated ? TXT("Подключить заново") : TXT("Подключить"));
            m_btn->setVisible(s == State::Off || s == State::Outdated);
            m_off->setVisible(have);
            QString st;
            switch (s)
            {
            case State::Off: st = TXT("Не подключено"); break;
            case State::On: st = TXT("Подключено"); break;
            case State::Outdated: st = TXT("Подключено не полностью"); break;
            case State::Blocked: st = TXT("Подключено, но хуки выключены в самом Claude Code (disableAllHooks)"); break;
            case State::Broken: st = TXT("В файле настроек Claude Code ошибка — StartMenu его не трогает"); break;
            }
            m_state->setText(note.isEmpty() ? st : st + QStringLiteral(". ") + note);
        }

    private:
        void act(bool on)
        {
            const ClaudeHooks::Result r = ClaudeHooks::apply(on);
            refresh(!r.ok ? TXT("Файл не изменён: %1").arg(r.error) : r.backup.isEmpty() ? QString() : TXT("Копия прежнего файла: %1").arg(QFileInfo(r.backup).fileName()));
        }

        QLabel* m_text = nullptr;
        QLabel* m_state = nullptr;
        QPushButton* m_btn = nullptr;
        QPushButton* m_off = nullptr;
    };

    SettingsPage* create(SettingsContext& ctx)
    {
        const SectionIndex idx = index();
        auto* page = new SettingsPage(title());
        SettingsContext* c = &ctx;

        SettingRow* enabledRow = page->addTop()->addRow(idx["taskbar.enabled"]);
        ctx.bindToggle(enabledRow, &Settings::taskbarEnabled);
        enabledRow->setResetHandler({}); // сброс здесь — то же, что выключить панель: хватает самого переключателя
        // Панель выключена: об этом сказано в главной строке (она всегда на виду), а у строки, по которой щёлкнули
        // или куда привёл поиск, — та же причина и кнопка. Саму панель по щелчку на элемент не включаем.
        const auto state = [enabledRow] {
            const QString off = Settings::get().taskbarEnabled ? QString() : TXT("Выключена: настройки ниже пока не действуют.");
            enabledRow->setShortDescription(off);
            const QString text = off.isEmpty() ? TXT("Выключите, и панель Windows вернётся сразу.") : off;
            if (enabledRow->description() != text)
                enabledRow->setDescription(text);
            enabledRow->setNow(!off.isEmpty() ? QString() : Settings::get().taskbarHideNative ? TXT("Сейчас включена вместо панели Windows.") : TXT("Сейчас включена рядом с панелью Windows."));
        };
        state();
        ctx.onChange(enabledRow, state);
        page->setGate([] { return Settings::get().taskbarEnabled ? QString() : TXT("Своя панель задач выключена."); }, TXT("Включить"), [c] {
            Settings::get().taskbarEnabled = true;
            c->changed();
            c->refreshAll();
        });
        ctx.onChange(page, [page] { page->updateGate(); });
        page->addTab(TXT("Вид"));
        SettingGroup* tb = page->addGroup();
        Collapsible* back = page->addFold(TXT("Фон"));
        Collapsible* tint = page->addFold(TXT("Тема и цвет"));
        Collapsible* adv = page->addAdvanced();
        page->addTab(TXT("Наполнение"));
        SettingGroup* items = page->addGroup();
        Collapsible* mine = page->addFold(TXT("Свои островки"));
        Collapsible* appsGroup = page->addFold(TXT("Программы на панели"));
        page->addTab(TXT("Трей"));
        SettingGroup* tray = page->addGroup();
        page->addTab(TXT("Часы и звук"));
        SettingGroup* clockGroup = page->addGroup(TXT("Часы"));
        SettingGroup* media = page->addGroup(TXT("Звук и микрофон"));
        page->addTab(TXT("События"));
        page->addHint(TXT("Остров — отдельная плашка на панели. Эти появляются сами, когда есть что показать, и потом исчезают."));
        Collapsible* screenGroup = page->addFold(TXT("Экран и буфер"));
        Collapsible* remindGroup = page->addFold(TXT("Напоминания"));
        Collapsible* workGroup = page->addFold(TXT("Работа и рендер"));
        page->addTab(TXT("В играх"));
        SettingGroup* games = page->addGroup();

        SettingRow* hideRow = adv->addRow(idx["taskbar.hideNative"]);
        ctx.bindToggle(hideRow, &Settings::taskbarHideNative);
        ctx.enableWhen(hideRow, [](const Settings& s) { return s.taskbarEnabled; });
        SettingRow* reserveRow = adv->addRow(idx["taskbar.reserve"]);
        ctx.bindToggle(reserveRow, &Settings::taskbarReserve);
        ctx.enableWhen(reserveRow, [](const Settings& s) { return s.taskbarEnabled; });
        ctx.blockWhen(reserveRow, [](const Settings& s) {
            return s.taskbarEnabled && s.taskbarAutoHide != 0 ? TXT("Панель прячется, поэтому место под неё не держим.") : QString();
        });
        SettingRow* lookRow = tb->addRow(idx["taskbar.look"]);
        CardPicker* lookCards = ctx.bindCards(lookRow, &Settings::taskbarLook,
                      {{TXT("Острова"), new PanelLookPreview(0), {}, TXT("Каждая группа на своей плитке")},
                       {TXT("Сплошная полоса"), new PanelLookPreview(1), {}, TXT("Один фон во всю ширину, без рамок. Группу видно, пока вы её тащите")},
                       {TXT("Полоса с чёрточками"), new PanelLookPreview(2), {}, TXT("То же, но между соседними группами тонкая черта")},
                       {TXT("Одна плашка"), new PanelLookPreview(3), {}, TXT("Соседние группы срастаются в одну плашку; унесённая далеко отделяется")},
                       {TXT("По ситуации"), new PanelLookPreview(4), {}, TXT("На рабочем столе плашка, а при развёрнутом окне сплошная полоса")}});
        ctx.describeNow(lookRow, [](const Settings& s) {
            switch (s.taskbarLook)
            {
            case 0: return TXT("Сейчас острова: у каждой группы своя плашка.");
            case 1: return TXT("Сейчас сплошная полоса: один фон во всю ширину.");
            case 2: return TXT("Сейчас полоса с чёрточками: один фон, группы разделены линиями.");
            case 3: return TXT("Сейчас одна плашка: соседние группы срослись.");
            default: return TXT("Сейчас по ситуации: на столе плашка, при развёрнутом окне полоса.");
            }
        }, TXT("Щёлкните другую карточку, и панель сразу поменяется. Группы двигаются мышью в любом виде."));
        lookCards->setAspect(2.2);
        lookCards->setMinCardWidth(150); // три в ряд и крупно; вид можно выбрать и при выключенной панели
        lookRow->setProperty("inAdvance", true);
        SettingRow* sideRow = tb->addRow(idx["taskbar.side"]);
        ctx.describeNow(sideRow, [](const Settings& s) {
            return s.taskbarSide == 0 ? TXT("Сейчас снизу.") : s.taskbarSide == 1 ? TXT("Сейчас сверху.") : s.taskbarSide == 2 ? TXT("Сейчас слева.") : TXT("Сейчас справа.");
        });
        ctx.bindCombo(sideRow, &Settings::taskbarSide, {TXT("Снизу"), TXT("Сверху"), TXT("Слева"), TXT("Справа")});
        ctx.enableWhen(sideRow, [](const Settings& s) { return s.taskbarEnabled; });
        SettingRow* screensRow = tb->addRow(idx["taskbar.screens"]);
        ctx.bindCombo(screensRow, &Settings::taskbarScreens, {TXT("Панель Windows"), TXT("Повтор основной"), TXT("Только «Пуск»"), TXT("Отдельный набор")});
        ctx.enableWhen(screensRow, [](const Settings& s) { return s.taskbarEnabled; });
        SettingRow* screenAppsRow = tb->addRow(idx["taskbar.screenApps"]);
        ctx.bindCombo(screenAppsRow, &Settings::taskbarScreenApps, {TXT("Все окна на всех панелях"), TXT("На основной все, на других свои"), TXT("На каждой только свои")});
        ctx.enableWhen(screenAppsRow, [](const Settings& s) { return s.taskbarEnabled && s.taskbarScreens != 0; });
        SettingRow* autoRow = tb->addRow(idx["taskbar.autoHide"]);
        ctx.describeNow(autoRow, [](const Settings& s) {
            return s.taskbarAutoHide == 0 ? TXT("Сейчас панель всегда на виду.") : s.taskbarAutoHide == 1 ? TXT("Сейчас панель всегда спрятана.") : TXT("Сейчас прячется, когда мешает окно.");
        });
        ctx.bindCombo(autoRow, &Settings::taskbarAutoHide, {TXT("Не прятать"), TXT("Всегда"), TXT("Когда мешает окно")});
        ctx.enableWhen(autoRow, [](const Settings& s) { return s.taskbarEnabled; });
        const QString later = TXT("Выбор сохранён — увидите после включения.");
        QObject::connect(lookCards, &CardPicker::activated, page, [page, lookRow, later] { page->showGate(lookRow, later); });
        SettingRow* likeRow = back->addRow(idx["taskbar.match"]);
        ctx.describeNow(likeRow, [](const Settings& s) {
            return s.taskbarMatch == 0 ? TXT("Сейчас панель берёт фон у меню.") : s.taskbarMatch == 1 ? TXT("Сейчас меню берёт фон у панели.") : TXT("Сейчас у каждого свой фон.");
        });
        ctx.bindCombo(likeRow, &Settings::taskbarMatch, {TXT("Панель как меню"), TXT("Меню как панель"), TXT("Каждый по-своему")});
        ctx.enableWhen(likeRow, [](const Settings& s) { return s.taskbarEnabled; });
        SettingRow* opacityRow = back->addRow(idx["taskbar.opacity"]);
        ctx.bindSlider(opacityRow, &Settings::taskbarOpacity, 0, 100, QStringLiteral("%"));
        ctx.enableWhen(opacityRow, [](const Settings& s) { return s.taskbarEnabled; });
        ctx.blockWhen(opacityRow, [](const Settings& s) {
            return s.taskbarEnabled && s.taskbarMatch == 0 ? TXT("Берётся у меню. Своё значение — при «Каждый по-своему».") : QString();
        });
        SettingRow* blurRow = back->addRow(idx["taskbar.blur"]);
        ctx.bindToggle(blurRow, &Settings::taskbarBlur);
        ctx.enableWhen(blurRow, [](const Settings& s) { return s.taskbarEnabled; });
        ctx.blockWhen(blurRow, [](const Settings& s) {
            return s.taskbarEnabled && s.taskbarMatch != 2 ? TXT("Берётся у меню. Своё значение — при «Каждый по-своему».") : QString();
        });
        SettingRow* styleRow = adv->addRow(idx["taskbar.style"]);
        ctx.bindCombo(styleRow, &Settings::taskbarStyle,
                      {TXT("Как у меню"), TXT("Классический"), TXT("Studio"), TXT("Bento"), TXT("Fluent")});
        ctx.enableWhen(styleRow, [](const Settings& s) { return s.taskbarEnabled; });
        SettingRow* accentRow = tint->addRow(idx["taskbar.accent"]);
        ctx.bindCombo(accentRow, &Settings::panelAccent, {TXT("Монохром"), TXT("Цвет акцента")});
        ctx.enableWhen(accentRow, [](const Settings& s) { return s.taskbarEnabled; });
        SettingRow* themeRow = tint->addRow(idx["taskbar.theme"]);
        ctx.bindCombo(themeRow,
                      IntField{[](const Settings& s) { return s.taskbarTheme + 1; }, [](Settings& s, int v) { s.taskbarTheme = std::clamp(v - 1, -1, 2); }, nullptr},
                      {TXT("Как у меню"), TXT("Тёмная"), TXT("Светлая"), TXT("Как в Windows")});
        ctx.enableWhen(themeRow, [](const Settings& s) { return s.taskbarEnabled; });
        SettingRow* inkRow = adv->addRow(idx["taskbar.ink"]);
        ctx.bindToggle(inkRow, &Settings::taskbarInk);
        ctx.enableWhen(inkRow, [](const Settings& s) { return s.taskbarEnabled; });

        // ---- Элементы ----
        SettingRow* itemsRow = items->addRow(idx["taskbar.items"]);
        auto* tbEditor = new TaskbarEditor;
        itemsRow->setControl(tbEditor, SettingRow::Place::Below);
        itemsRow->setProperty("inAdvance", true); // состав можно собрать заранее, до включения панели
        tbEditor->onEdited = [c, page, itemsRow, later] {
            c->changed();
            page->showGate(itemsRow, later);
        };
        tbEditor->onOpenWidget = [c](const QString& rowId) {
            if (auto* w = qobject_cast<SettingsWindow*>(c->window()))
                w->openSetting(rowId);
        };
        tbEditor->reload();   // строки уже построены конструктором — перестроить со ссылками на настройки виджетов
        ctx.onRefresh(tbEditor, [tbEditor] { tbEditor->reload(); });
        ctx.onChange(tbEditor, [tbEditor] { tbEditor->reloadIfChanged(); });
        itemsRow->setProperty("tabReset", true);
        ctx.trackModified(
            itemsRow, [](const Settings& s, const Settings&) { return s.taskbarItemsSet; },
            [](Settings& s, const Settings&) {
                s.taskbarItems = Taskbar::defaults();
                s.taskbarItemsSet = false;
            });

        SettingRow* graphsRow = items->addRow(idx["taskbar.graphs"]);
        ctx.bindToggle(graphsRow, &Settings::taskbarGraphs);
        ctx.enableWhen(graphsRow, [](const Settings& s) { return s.taskbarEnabled; });

        SettingRow* lyricsRow = items->addRow(idx["taskbar.lyrics"]);
        ctx.bindToggle(lyricsRow, &Settings::taskbarLyrics);
        ctx.enableWhen(lyricsRow, [](const Settings& s) { return s.taskbarEnabled; });
        SettingRow* lyricsLightRow = items->addRow(idx["taskbar.lyricsLight"]);
        ctx.bindCombo(lyricsLightRow, IntField{[](const Settings& s) { return s.taskbarLyricsLight; }, [](Settings& s, int v) { s.taskbarLyricsLight = v; }, nullptr},
                      {TXT("По словам"), TXT("Вся строка")});
        ctx.enableWhen(lyricsLightRow, [](const Settings& s) { return s.taskbarEnabled && s.taskbarLyrics; });
        SettingRow* lyricsDelayRow = items->addRow(idx["taskbar.lyricsDelay"]);
        ctx.bindSlider(lyricsDelayRow, &Settings::taskbarLyricsDelay, -20, 20)->setFormatter([](int v) {
            const QString sec = Lang::locale().toString(std::abs(v) / 10.0, 'f', 1);
            return TXT("%1 с").arg(v == 0 ? QStringLiteral("0") : (v > 0 ? QStringLiteral("+") : QStringLiteral("−")) + sec);
        });
        ctx.enableWhen(lyricsDelayRow, [](const Settings& s) { return s.taskbarEnabled && s.taskbarLyrics; });

        // ---- Свои островки ----
        SettingRow* mineRow = mine->addRow(idx["taskbar.islands"]);
        ctx.bindToggle(mineRow, &Settings::taskbarIslands);
        auto* mineList = new IslandEditor;
        mine->group()->addWidget(mineList);
        mineList->onEdited = [c, tbEditor, mineList] {
            // Список элементов выше станет длиннее или короче: свои островки остаются под курсором
            QScrollArea* area = nullptr;
            for (QWidget* w = mineList->parentWidget(); w && !area; w = w->parentWidget())
                area = qobject_cast<QScrollArea*>(w);
            const auto top = [mineList, area] { return mineList->mapTo(area->viewport(), QPoint()).y(); };
            const bool hold = area && mineList->isVisible();
            const int was = hold ? top() : 0;
            c->changed();
            tbEditor->reload();
            if (!hold)
                return;
            const auto keep = [area, top, was] {
                for (int i = 0; i < 3; ++i) // раскладка поднимается по одному уровню за раз
                {
                    QCoreApplication::sendPostedEvents(nullptr, QEvent::LayoutRequest);
                    if (area->widget() && area->widget()->layout())
                        area->widget()->layout()->activate();
                    QEvent fit(QEvent::LayoutRequest);
                    QCoreApplication::sendEvent(area, &fit);
                }
                area->verticalScrollBar()->setValue(area->verticalScrollBar()->value() + top() - was);
            };
            keep();
            QTimer::singleShot(0, mineList, keep); // высота строк с переносом уточняется следующим кругом
        };
        ctx.showWhen(mineList->parentWidget() ? mineList->parentWidget() : mineList, [](const Settings& s) { return s.taskbarIslands; });
        ctx.onChange(mineList, [mineList, tbEditor] {
            if (UserIsland::enabled() == Settings::get().taskbarIslands)
                return;
            UserIsland::setEnabled(Settings::get().taskbarIslands);
            tbEditor->reload();
            mineList->reload();
        });

        // ---- Трей: какие значки показывать (остальные за стрелкой) ----
        SettingRow* nativeTrayRow = tray->addRow(idx["taskbar.trayNative"]);
        ctx.bindToggle(nativeTrayRow, &Settings::taskbarTrayNative);
        ctx.enableWhen(nativeTrayRow, [](const Settings& s) { return s.taskbarEnabled; });
        SettingRow* trayColorRow = tray->addRow(idx["taskbar.trayColor"]);
        ctx.bindCombo(trayColorRow, &Settings::taskbarTrayColor, {TXT("Монохром"), TXT("Как в программе")});
        ctx.enableWhen(trayColorRow, [](const Settings& s) { return s.taskbarEnabled; });
        SettingRow* trayOpenRow = tray->addRow(idx["taskbar.trayOpen"]);
        ctx.bindCombo(trayOpenRow, &Settings::taskbarTrayOpen, {TXT("Раскрывает на панели"), TXT("Открывает окошко")});
        ctx.enableWhen(trayOpenRow, [](const Settings& s) { return s.taskbarEnabled; });
        SettingRow* trayNewRow = tray->addRow(idx["taskbar.trayNewFold"]);
        ctx.bindToggle(trayNewRow, &Settings::taskbarTrayNewFold);
        ctx.enableWhen(trayNewRow, [](const Settings& s) { return s.taskbarEnabled; });
        SettingRow* trayRow = tray->addRow(idx["taskbar.tray"]);
        auto* trayEditor = new TrayIconsEditor;
        trayRow->setControl(trayEditor, SettingRow::Place::Below);
        trayRow->setProperty("inAdvance", true);
        trayEditor->onEdited = [c, page, trayRow, later] {
            c->changed();
            page->showGate(trayRow, later);
        };
        ctx.onRefresh(trayEditor, [trayEditor] { trayEditor->reload(); });
        ctx.trackModified(
            trayRow, [](const Settings& s, const Settings&) { return !s.taskbarTrayHidden.isEmpty() || !s.taskbarTrayGone.isEmpty(); },
            [](Settings&, const Settings&) { Settings::editTray([](Settings& st) { st.taskbarTrayHidden.clear(); st.taskbarTrayGone.clear(); }, false); });

        // ---- Программы ----
        SettingRow* progRow = appsGroup->addRow(idx["taskbar.progress"]);
        ctx.bindToggle(progRow, &Settings::taskbarProgress);
        ctx.enableWhen(progRow, [](const Settings& s) { return s.taskbarEnabled; });
        SettingRow* badgeRow = appsGroup->addRow(idx["taskbar.badges"]);
        ctx.bindToggle(badgeRow, &Settings::taskbarBadges);
        ctx.enableWhen(badgeRow, [](const Settings& s) { return s.taskbarEnabled; });
        SettingRow* numRow = appsGroup->addRow(idx["taskbar.numbers"]);
        ctx.bindToggle(numRow, &Settings::taskbarNumbers);
        ctx.enableWhen(numRow, [](const Settings& s) { return s.taskbarEnabled; });
        ctx.blockWhen(numRow, [](const Settings& s) {
            return s.taskbarEnabled && !s.winKey ? TXT("Нужна клавиша Win: «Запуск и игры › Как открывать меню «Пуск»».") : QString();
        }, QStringLiteral("keys.startMenuKind"));
        SettingRow* midRow = appsGroup->addRow(idx["taskbar.middleClose"]);
        ctx.bindCombo(midRow, &Settings::taskbarMiddleClose, {TXT("Новое окно"), TXT("Закрыть окно")});
        ctx.enableWhen(midRow, [](const Settings& s) { return s.taskbarEnabled; });
        SettingRow* volRow = appsGroup->addRow(idx["taskbar.appVolume"]);
        ctx.bindToggle(volRow, &Settings::taskbarAppVolume);
        ctx.enableWhen(volRow, [](const Settings& s) { return s.taskbarEnabled; });

        // ---- Claude Code и рендер ----
        SettingRow* claudeRow = workGroup->addRow(idx["taskbar.claude"]);
        auto* claudeLink = new ClaudeLink;
        claudeRow->setControl(claudeLink, SettingRow::Place::Below);
        ctx.onRefresh(claudeLink, [claudeLink] { claudeLink->refresh(); });
        // Без панели значка нет; уже подключённое оставляем доступным, чтобы можно было отключить
        ctx.enableWhen(claudeRow, [](const Settings& s) { return s.taskbarEnabled || ClaudeHooks::state() != ClaudeHooks::State::Off; });

        SettingRow* renderRow = workGroup->addRow(idx["taskbar.render"]);
        ctx.bindToggle(renderRow, &Settings::taskbarRender);
        ctx.enableWhen(renderRow, [](const Settings& s) { return s.taskbarEnabled; });
        SettingRow* sleepRow = workGroup->addRow(idx["taskbar.renderSleep"]);
        ctx.bindToggle(sleepRow, &Settings::taskbarRenderSleep);
        ctx.enableWhen(sleepRow, [](const Settings& s) { return s.taskbarEnabled; });
        ctx.blockWhen(sleepRow, [](const Settings& s) {
            return s.taskbarEnabled && !s.taskbarRender ? TXT("Сначала включите «Сторож рендера».") : QString();
        });

        // ---- Плеер и звук ----
        SettingRow* expandRow = media->addRow(idx["taskbar.soundExpand"]);
        ctx.bindToggle(expandRow, &Settings::taskbarSoundExpand);
        ctx.enableWhen(expandRow, [](const Settings& s) { return s.taskbarEnabled; });
        SettingRow* btnRow = media->addRow(idx["taskbar.soundButtons"]);
        auto* chips = new MetricChips({QStringLiteral("Wi-Fi"), QStringLiteral("Bluetooth"), TXT("Режим полёта"), TXT("Не беспокоить"), TXT("Микрофон"), TXT("Вывод звука")});
        btnRow->setControl(chips, SettingRow::Place::Below);
        chips->setMask(Settings::get().taskbarSoundBtns);
        ctx.onRefresh(chips, [chips] { chips->setMask(Settings::get().taskbarSoundBtns); });
        chips->onChanged = [c, chips](int mask) {
            if (c->loading())
                return;
            if ((mask & 63) == 0) // хотя бы одна кнопка
            {
                chips->setMask(Settings::get().taskbarSoundBtns);
                return;
            }
            Settings::get().taskbarSoundBtns = mask & 63;
            c->changed();
        };
        ctx.trackModified(
            btnRow, [](const Settings& s, const Settings& d) { return s.taskbarSoundBtns != d.taskbarSoundBtns; },
            [](Settings& s, const Settings& d) { s.taskbarSoundBtns = d.taskbarSoundBtns; });
        ctx.enableWhen(btnRow, [](const Settings& s) { return s.taskbarEnabled && s.taskbarSoundExpand; });

        SettingRow* privRow = media->addRow(idx["taskbar.privacyDot"]);
        ctx.bindToggle(privRow, &Settings::taskbarPrivacyDot);
        ctx.enableWhen(privRow, [](const Settings& s) { return s.taskbarEnabled; });

        SettingRow* tempRow = clockGroup->addRow(idx["taskbar.clockWeather"]);
        ctx.bindToggle(tempRow, &Settings::taskbarClockWeather);
        ctx.enableWhen(tempRow, [](const Settings& s) { return s.taskbarEnabled; });
        SettingRow* zonesRow = clockGroup->addRow(idx["taskbar.zones"]);
        ctx.bindToggle(zonesRow, &Settings::taskbarCities);
        auto* zonesEditor = new CityListEditor;
        zonesRow->addBelow(zonesEditor);
        zonesEditor->onEdited = [c = &ctx] { c->changed(); };
        ctx.onChange(zonesEditor, [zonesEditor] { zonesEditor->reload(); }); // тот же список правят и в «Виджетах»
        ctx.enableWhen(zonesRow, [](const Settings& s) { return s.taskbarEnabled; });
        SettingRow* notifyRow = clockGroup->addRow(idx["taskbar.notify"]);
        ctx.bindToggle(notifyRow, &Settings::taskbarNotify);
        ctx.enableWhen(notifyRow, [](const Settings& s) { return s.taskbarEnabled; });
        notifyRow->addBelow(new NotifyAccess);
        SettingRow* focusRow = clockGroup->addRow(idx["taskbar.focusMin"]);
        ctx.bindCombo(focusRow,
                      IntField{[](const Settings& s) { return s.taskbarFocusMin == 25 ? 0 : (s.taskbarFocusMin == 90 ? 2 : 1); },
                               [](Settings& s, int v) { s.taskbarFocusMin = v == 0 ? 25 : (v == 2 ? 90 : 50); }, nullptr},
                      {TXT("%1 мин").arg(25), TXT("%1 мин").arg(50), TXT("%1 мин").arg(90)});
        ctx.enableWhen(focusRow, [](const Settings& s) { return s.taskbarEnabled; });
        SettingRow* tearRow = clockGroup->addRow(idx["taskbar.timerTear"]);
        ctx.bindSlider(tearRow, &Settings::taskbarTimerTear, 100, 800, QStringLiteral(" px"));
        ctx.enableWhen(tearRow, [](const Settings& s) { return s.taskbarEnabled; });

        SettingRow* capsuleRow = screenGroup->addRow(idx["taskbar.capsule"]);
        ctx.bindToggle(capsuleRow, &Settings::taskbarCapsule);
        ctx.enableWhen(capsuleRow, [](const Settings& s) { return s.taskbarEnabled; });
        SettingRow* shotRow = screenGroup->addRow(idx["taskbar.shotIsland"]);
        ctx.bindToggle(shotRow, &Settings::taskbarShotIsland);
        ctx.enableWhen(shotRow, [](const Settings& s) { return s.taskbarEnabled; });
        SettingRow* copyRow = screenGroup->addRow(idx["taskbar.copyIsland"]);
        ctx.bindToggle(copyRow, &Settings::taskbarCopyIsland);
        ctx.enableWhen(copyRow, [](const Settings& s) { return s.taskbarEnabled; });

        SettingRow* capsRow = screenGroup->addRow(idx["taskbar.capsIsland"]);
        ctx.bindToggle(capsRow, &Settings::taskbarCapsIsland);
        ctx.enableWhen(capsRow, [](const Settings& s) { return s.taskbarEnabled; });

        SettingRow* colorRow = screenGroup->addRow(idx["taskbar.colorIsland"]);
        ctx.bindToggle(colorRow, &Settings::taskbarColorIsland);
        ctx.enableWhen(colorRow, [](const Settings& s) { return s.taskbarEnabled; });

        SettingRow* palRow = screenGroup->addRow(idx["taskbar.palette"]);
        ctx.bindToggle(palRow, &Settings::taskbarPalette);
        ctx.enableWhen(palRow, [](const Settings& s) { return s.taskbarEnabled; });
        SettingRow* returnRow = remindGroup->addRow(idx["taskbar.return"]);
        ctx.bindToggle(returnRow, &Settings::taskbarReturn);
        ctx.enableWhen(returnRow, [](const Settings& s) { return s.taskbarEnabled; });
        SettingRow* appRow = workGroup->addRow(idx["taskbar.appIslands"]);
        ctx.bindToggle(appRow, &Settings::taskbarAppIslands);
        ctx.enableWhen(appRow, [](const Settings& s) { return s.taskbarEnabled; });
        SettingRow* meetRow = remindGroup->addRow(idx["taskbar.meeting"]);
        meetRow->addBelow(new CalendarLink(ctx));
        ctx.enableWhen(meetRow, [](const Settings& s) { return s.taskbarEnabled; });
        SettingRow* waitRow = remindGroup->addRow(idx["taskbar.wait"]);
        ctx.bindToggle(waitRow, &Settings::taskbarWait);
        ctx.enableWhen(waitRow, [](const Settings& s) { return s.taskbarEnabled; });
        SettingRow* attentionRow = remindGroup->addRow(idx["taskbar.attention"]);
        ctx.bindCards(attentionRow, &Settings::taskbarAttention, {{TXT("Заметно")}, {TXT("Спокойно")}, {TXT("Выкл.")}})->setMinCardWidth(96);
        ctx.enableWhen(attentionRow, [](const Settings& s) { return s.taskbarEnabled; });
        SettingRow* loadRow = screenGroup->addRow(idx["taskbar.downloads"]);
        ctx.bindToggle(loadRow, &Settings::taskbarDownloads);
        ctx.enableWhen(loadRow, [](const Settings& s) { return s.taskbarEnabled; });
        SettingRow* edgeRow = workGroup->addRow(idx["taskbar.edge"]);
        ctx.bindToggle(edgeRow, &Settings::taskbarEdge);
        ctx.enableWhen(edgeRow, [](const Settings& s) { return s.taskbarEnabled; });

        SettingRow* shelfRow = screenGroup->addRow(idx["taskbar.shelf"]);
        ctx.bindToggle(shelfRow, &Settings::taskbarShelf);
        ctx.enableWhen(shelfRow, [](const Settings& s) { return s.taskbarEnabled; });

        // ---- Недавние файлы и игры ----
        SettingRow* recentRow = appsGroup->addRow(recentInfo());
        Toggle* recent = ctx.bindToggle(recentRow, &Settings::recentProjects);
        ctx.onChange(recent, [recent] {
            const QSignalBlocker b(recent);
            recent->setChecked(Settings::get().recentProjects);
        });
        // Пока старый переключатель стоит ещё и в разделе «Меню», он не должен показывать прошлое
        QObject::connect(recent, &QAbstractButton::toggled, recent, [c = &ctx] { c->refreshAll(); }, Qt::QueuedConnection);
        SettingRow* gameRow = games->addRow(idx["taskbar.gameBar"]);
        ctx.bindCombo(gameRow, &Settings::taskbarGameBar, {TXT("Вместе с меню"), TXT("Не показывать")});
        ctx.enableWhen(gameRow, [](const Settings& s) { return s.taskbarEnabled; });
        SettingRow* gameItemsRow = games->addRow(idx["taskbar.gameItems"]);
        ctx.bindCombo(gameItemsRow, &Settings::taskbarGameItems, {TXT("Звук, плеер, часы"), TXT("Вся панель")});
        ctx.enableWhen(gameItemsRow, [](const Settings& s) { return s.taskbarEnabled; });
        ctx.blockWhen(gameItemsRow, [](const Settings& s) {
            return s.taskbarEnabled && s.taskbarGameBar != 0 ? TXT("Панель в игре не показывается.") : QString();
        });

        // ---- Дополнительно ----
        SettingRow* modeRow = adv->addRow(idx["taskbar.mode"]);
        QComboBox* modes = ctx.bindCombo(modeRow, &Settings::taskbarMode,
                      {TXT("Острова по краям"), TXT("Острова вместе по центру"), TXT("Сплошная подложка")});
        // Подложка рисуется только под «Островами»; в других видах её нет в списке, а сохранённое значение не меняется
        // (там оно ведёт себя как «по краям»)
        const auto fitModes = [modes] {
            const Settings& s = Settings::get();
            const bool strip = s.taskbarLook == 0;
            const QSignalBlocker b(modes);
            if (!strip && modes->count() == 3)
                modes->removeItem(2);
            else if (strip && modes->count() == 2)
                modes->addItem(TXT("Сплошная подложка"));
            modes->setCurrentIndex(strip || s.taskbarMode != 2 ? s.taskbarMode : 0);
        };
        fitModes();
        ctx.onChange(modes, fitModes);
        ctx.enableWhen(modeRow, [](const Settings& s) { return s.taskbarEnabled; });
        ctx.blockWhen(modeRow, [](const Settings& s) { return s.panelSide() && s.taskbarMode == 1 ? TXT("Панель сбоку — островки стоят у краёв.") : QString(); }, QStringLiteral("taskbar.side"));
        SettingRow* weeksRow = clockGroup->addRow(idx["taskbar.calWeeks"]);
        ctx.bindToggle(weeksRow, &Settings::taskbarCalWeeks);
        ctx.enableWhen(weeksRow, [](const Settings& s) { return s.taskbarEnabled; });
        return page;
    }

    // Строки панели, которые показывают другие разделы
    bool elsewhere(const QString& id)
    {
        return id.startsWith(QLatin1String("taskbar.ambient"));
    }
    SectionIndex pick(const QString& prefix)
    {
        QList<SettingInfo> out;
        const SectionIndex all = index();
        for (const SettingInfo& i : all.list())
            if (prefix.isEmpty() ? !elsewhere(i.id) : i.id.startsWith(prefix))
                out.append(i);
        return SectionIndex(out);
    }
    SectionIndex ownIndex()
    {
        QList<SettingInfo> out = pick({}).list();
        // Пока раздел «Меню» тоже держит эту строку, поиск ведёт туда (id не повторяются между разделами);
        // уберут там — строка сама войдёт в индекс здесь
        const SectionIndex menu = windowSection().index();
        if (std::none_of(menu.list().cbegin(), menu.list().cend(), [](const SettingInfo& i) { return i.id == recentInfo().id; }))
            out.append(recentInfo());
        return SectionIndex(out);
    }

    // Только поля Settings
    void reset(Settings& s, const Settings& d)
    {
        s.taskbarEnabled = d.taskbarEnabled;
        s.taskbarHideNative = d.taskbarHideNative;
        s.taskbarReserve = d.taskbarReserve;
        s.taskbarSide = d.taskbarSide;
        s.taskbarScreens = d.taskbarScreens;
        s.taskbarScreenApps = d.taskbarScreenApps;
        s.taskbarAutoHide = d.taskbarAutoHide;
        s.taskbarShelfX = d.taskbarShelfX;
        s.taskbarWaitX = d.taskbarWaitX;
        s.taskbarWaitSideX = d.taskbarWaitSideX;
        s.taskbarShelfSideX = d.taskbarShelfSideX;
        s.taskbarInk = d.taskbarInk;
        s.taskbarMatch = d.taskbarMatch;
        s.taskbarBlur = d.taskbarBlur;
        s.taskbarOpacity = d.taskbarOpacity;
        s.taskbarLook = d.taskbarLook;
        s.taskbarStyle = d.taskbarStyle;
        s.taskbarTheme = d.taskbarTheme;
        s.panelAccent = d.panelAccent;
        s.taskbarMode = d.taskbarMode;
        s.taskbarCalWeeks = d.taskbarCalWeeks;
        s.taskbarSoundExpand = d.taskbarSoundExpand;
        s.taskbarSoundBtns = d.taskbarSoundBtns;
        s.taskbarTrayOpen = d.taskbarTrayOpen;
        s.taskbarTrayNewFold = d.taskbarTrayNewFold;
        s.taskbarPrivacyDot = d.taskbarPrivacyDot;
        s.taskbarClockWeather = d.taskbarClockWeather;
        s.taskbarShotIsland = d.taskbarShotIsland;
        s.taskbarCopyIsland = d.taskbarCopyIsland;
        s.taskbarCapsule = d.taskbarCapsule;
        s.taskbarGraphs = d.taskbarGraphs;
        s.taskbarLyrics = d.taskbarLyrics;
        s.taskbarLyricsLight = d.taskbarLyricsLight;
        s.taskbarLyricsDelay = d.taskbarLyricsDelay;
        s.taskbarCapsIsland = d.taskbarCapsIsland;
        s.taskbarColorIsland = d.taskbarColorIsland;
        s.taskbarShelf = d.taskbarShelf;
        s.taskbarDownloads = d.taskbarDownloads;
        s.taskbarWait = d.taskbarWait;
        s.taskbarAttention = d.taskbarAttention;
        s.taskbarEdge = d.taskbarEdge;
        s.taskbarPalette = d.taskbarPalette;
        s.taskbarReturn = d.taskbarReturn;
        s.taskbarAppIslands = d.taskbarAppIslands;
        // личное не трогаем: города, ссылка календаря, острова своих программ, скрытые значки трея
        s.taskbarTimerTear = d.taskbarTimerTear;
        s.taskbarFocusMin = d.taskbarFocusMin;
        s.taskbarProgress = d.taskbarProgress;
        s.taskbarBadges = d.taskbarBadges;
        s.taskbarAppVolume = d.taskbarAppVolume;
        s.taskbarMiddleClose = d.taskbarMiddleClose;
        s.taskbarNumbers = d.taskbarNumbers;
        s.taskbarNotify = d.taskbarNotify;
        s.taskbarRender = d.taskbarRender;
        s.taskbarRenderSleep = d.taskbarRenderSleep;
        s.taskbarTrayColor = d.taskbarTrayColor;
        s.taskbarTrayNative = d.taskbarTrayNative;
        s.taskbarItems = Taskbar::defaults();
        s.taskbarItemsSet = false;
        s.taskbarGameBar = d.taskbarGameBar;
        s.taskbarGameItems = d.taskbarGameItems;
        s.recentProjects = d.recentProjects;
    }
}

SectionIndex panelPlayerIndex() { return pick(QStringLiteral("taskbar.ambient")); }

void addPanelPlayerRows(SettingsContext& ctx, SettingGroup* media)
{
        const SectionIndex idx = panelPlayerIndex();
        SettingRow* ambRow = media->addRow(idx["taskbar.ambient"]);
        ctx.bindToggle(ambRow, &Settings::taskbarAmbient);
        const auto needPanel = [](const Settings& s) { return s.taskbarEnabled ? QString() : TXT("Нужна своя панель задач."); };
        ctx.blockWhen(ambRow, needPanel, QStringLiteral("taskbar.enabled"));
        SettingRow* ambLevelRow = media->addRow(idx["taskbar.ambientLevel"]);
        ctx.bindSlider(ambLevelRow, &Settings::taskbarAmbientLevel, 10, 100, QStringLiteral("%"));
        ctx.enableWhen(ambLevelRow, [](const Settings& s) { return s.taskbarEnabled && s.taskbarAmbient; });
        ctx.blockWhen(ambLevelRow, needPanel, QStringLiteral("taskbar.enabled"));
}

void resetPanelPlayer(Settings& s, const Settings& d)
{
    s.taskbarAmbient = d.taskbarAmbient;
    s.taskbarAmbientLevel = d.taskbarAmbientLevel;
}

SectionDef taskbarSection()
{
    return {QStringLiteral("taskbar"), title(), SectionIcon::Taskbar, &ownIndex, &create, &reset};
}
