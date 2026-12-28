#include "WidgetRegistry.h"
#include "../Lang.h"
#include "../settings/Previews.h"
#include "MixerWidget.h"
#include "SystemMonitorWidget.h"
#include "NotesWidget.h"
#include "ClockWidget.h"
#include "AiLimitsWidget.h"
#include "ClipboardWidget.h"
#include "TimerWidget.h"
#include "RecentWidget.h"
#include "MicWidget.h"
#include "PlayerWidget.h"
#include "ShelfWidget.h"
#include "WeatherWidget.h"
#include "TodayWidget.h"
#include "EnergyWidget.h"
#include "CountdownWidget.h"
#include "IslandsWidget.h"

namespace WidgetRegistry
{
const QList<WidgetInfo>& all()
{
    // Новый виджет — ещё одна запись здесь (и его файлы в src/widgets + CMakeLists.txt)
    static const QList<WidgetInfo> list{
        {MixerWidget::widgetId(), &MixerWidget::widgetTitle,
         [] { return TXT("Панель громкости отдельных программ рядом с меню: слева, справа или в любом месте, перетаскиваемая мышью."); },
         [] { return TXT("звук громкость громче тише volume микшер программы"); },
         [](QWidget* owner) -> WidgetBase* { return new MixerWidget(owner); },
         [](int mode) -> PreviewWidget* { return new MixerPlacementPreview(mode); }},
        {SystemMonitorWidget::widgetId(), &SystemMonitorWidget::widgetTitle,
         [] { return TXT("Загрузка процессора, памяти, видеокарты и диска: в меню, на панели или в обоих местах. Какие показатели выводить, выбирается здесь же."); },
         [] { return TXT("система монитор процессор цп озу память видеокарта гп диск сеть cpu ram gpu network"); },
         [](QWidget* owner) -> WidgetBase* { return new SystemMonitorWidget(owner); },
         nullptr},
        {NotesWidget::widgetId(), &NotesWidget::widgetTitle,
         [] { return TXT("Быстрые заметки и список дел рядом с меню."); },
         [] { return TXT("заметки задачи список дела todo notes tasks"); },
         [](QWidget* owner) -> WidgetBase* { return new NotesWidget(owner); },
         nullptr},
        {ClockWidget::widgetId(), &ClockWidget::widgetTitle,
         [] { return TXT("Часы, календарь, дела на день и время в других городах."); },
         [] { return TXT("часы время дата календарь clock time date calendar"); },
         [](QWidget* owner) -> WidgetBase* { return new ClockWidget(owner); },
         nullptr},
        {AiLimitsWidget::widgetId(), &AiLimitsWidget::widgetTitle,
         [] { return TXT("Сколько лимитов подписки Claude и ChatGPT (Codex) израсходовано: в меню, на панели или в обоих местах. Сервисы выбираются здесь же; без согласия на чтение данных входа ничего не читается."); },
         [] { return TXT("лимиты ии claude chatgpt codex openai лимит подписка использование limits usage anthropic"); },
         [](QWidget* owner) -> WidgetBase* { return new AiLimitsWidget(owner); },
         nullptr},
        {ClipboardWidget::widgetId(), &ClipboardWidget::widgetTitle,
         [] { return TXT("История буфера обмена рядом с меню: клик по записи кладёт её обратно в буфер."); },
         [] { return TXT("буфер обмена история копировать вставить clipboard history copy paste"); },
         [](QWidget* owner) -> WidgetBase* { return new ClipboardWidget(owner); },
         nullptr},
        {TimerWidget::widgetId(), &TimerWidget::widgetTitle,
         [] { return TXT("Помодоро, таймер и секундомер рядом с меню."); },
         [] { return TXT("таймер секундомер помодоро отсчёт время timer stopwatch pomodoro countdown"); },
         [](QWidget* owner) -> WidgetBase* { return new TimerWidget(owner); },
         nullptr},
        {RecentWidget::widgetId(), &RecentWidget::widgetTitle,
         [] { return TXT("Недавно открытые файлы и быстрые папки рядом с меню."); },
         [] { return TXT("недавние файлы папки документы корзина быстрый доступ recent files folders documents"); },
         [](QWidget* owner) -> WidgetBase* { return new RecentWidget(owner); },
         nullptr},
        {MicWidget::widgetId(), &MicWidget::widgetTitle,
         [] { return TXT("Выключатель микрофона, чувствительность, уровень и программы, которые его используют."); },
         [] { return TXT("микрофон звук чувствительность уровень мьют заглушить mic microphone mute input level"); },
         [](QWidget* owner) -> WidgetBase* { return new MicWidget(owner); },
         nullptr},
        {PlayerWidget::widgetId(), [] { return TXT("Виджет «Плеер»"); },
         [] { return TXT("Плеер того, что играет в Windows (Spotify, браузер): большая обложка, перемотка и кнопки, а при малом размере — компактная строка. Пока включён, плеер над меню и в строке поиска не показывается."); },
         [] { return TXT("плеер музыка медиа трек обложка spotify player music media track cover"); },
         [](QWidget* owner) -> WidgetBase* { return new PlayerWidget(owner); },
         nullptr},
        {ShelfWidget::widgetId(), &ShelfWidget::widgetTitle,
         [] { return TXT("Полка для файлов и папок: бросьте сюда, чтобы потом перетащить или открыть."); },
         [] { return TXT("полка файлы папки перетащить бросить хранить shelf files folders drag drop stash"); },
         [](QWidget* owner) -> WidgetBase* { return new ShelfWidget(owner); },
         nullptr},
        {WeatherWidget::widgetId(), &WeatherWidget::widgetTitle,
         [] { return TXT("Погода и прогноз на 5 дней рядом с меню (Open-Meteo, без ключа). Отправляется только название города."); },
         [] { return TXT("погода прогноз температура город дождь weather forecast temperature city rain"); },
         [](QWidget* owner) -> WidgetBase* { return new WeatherWidget(owner); },
         nullptr},
        {TodayWidget::widgetId(), &TodayWidget::widgetTitle,
         [] { return TXT("Сколько времени вы сегодня за компьютером и в каких программах. Данные берутся из OpenDayTrace на этом компьютере и никуда не отправляются."); },
         [] { return TXT("сегодня время день статистика программы экранное время opendaytrace screen time today usage"); },
         [](QWidget* owner) -> WidgetBase* { return new TodayWidget(owner); },
         nullptr},
        {EnergyWidget::widgetId(), &EnergyWidget::widgetTitle,
         [] { return TXT("Сколько электричества берут процессор и видеокарта: сейчас и за день по часам. Видеокарта — пока только NVIDIA; чего измерить нельзя, того виджет не показывает."); },
         [] { return TXT("электричество энергия ватт мощность потребление расход киловатт power energy watt consumption electricity"); },
         [](QWidget* owner) -> WidgetBase* { return new EnergyWidget(owner); },
         nullptr},
        {CountdownWidget::widgetId(), &CountdownWidget::widgetTitle,
         [] { return TXT("Сколько дней до сдачи, отпуска или дня рождения. Дела берутся из календаря у часов; щелчок по строке делает дело главным."); },
         [] { return TXT("отсчёт дни осталось дедлайн сдача срок дата countdown deadline days left"); },
         [](QWidget* owner) -> WidgetBase* { return new CountdownWidget(owner); },
         nullptr},
        {IslandsWidget::widgetId(), &IslandsWidget::widgetTitle,
         [] { return TXT("Ваши островки со сценариями — карточками в меню: нажатия, колесо и перенос файлов работают так же, как на панели. Создать островок можно в настройках панели."); },
         [] { return TXT("свои островки сценарий скрипт кнопка разработчик islands script custom button developer"); },
         [](QWidget* owner) -> WidgetBase* { return new IslandsWidget(owner); },
         nullptr},
    };
    return list;
}

const WidgetInfo* find(const QString& id)
{
    for (const WidgetInfo& w : all())
        if (w.id == id)
            return &w;
    return nullptr;
}
}
