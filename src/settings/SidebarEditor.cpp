// Редактор боковой панели и нижней строки для окна настроек: список кнопок, диалог «своя кнопка», выбор метрик, эскиз меню.
#include "SidebarEditor.h"
#include "../Ask.h"
#include "Components.h"
#include "DragRow.h"
#include "../Config.h"
#include "../Glyphs.h"
#include "../Lang.h"
#include "../Shell.h"
#include "../SidebarLayout.h"
#include "../Skin.h"
#include "../Theme.h"
#include "../Updater.h"

#include <QScreen>
#include <QScrollArea>
#include <QButtonGroup>
#include <QDialog>
#include <QDate>
#include <QDir>
#include <QEnterEvent>
#include <QFileDialog>
#include <QFileInfo>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QLocale>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QSignalBlocker>
#include <QTime>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>
#include <algorithm>

using namespace SetUi;

namespace
{
    QToolButton* flatButton(const QString& text, const QString& tip)
    {
        auto* b = new QToolButton;
        b->setObjectName(QStringLiteral("flat"));
        b->setText(text);
        b->setToolTip(tip);
        b->setCursor(Qt::PointingHandCursor);
        return b;
    }

    // Значок файла или программы для списка и диалога; пустой — взять нечего (ссылка, файла нет)
    QPixmap fileIcon(const QString& iconPath, const QString& target, int logicalPx, qreal dpr)
    {
        const QString src = !iconPath.isEmpty() ? iconPath : target;
        if (src.trimmed().isEmpty() || Config::isWebLink(src))
            return {};
        QPixmap pm = WinShell::loadIcon(src, qRound(logicalPx * dpr));
        if (!pm.isNull())
            pm.setDevicePixelRatio(dpr);
        return pm;
    }

    // Цвет значка кнопки на фоне панели: обычный текст, выключенная — приглушённый
    QColor glyphColor(bool on)
    {
        return on ? pal().text : pal().disabledText;
    }

    QColor withAlpha(QColor c, int a)
    {
        c.setAlpha(std::clamp(a, 0, 255));
        return c;
    }

    // Один значок из набора или рисунок-заглушка для значка из файла
    void drawButtonGlyph(QPainter& p, const QString& id, const SideCustom* custom, const QPixmap& fileIconPm, const QRectF& box,
                         const QColor& color, const QColor& bg)
    {
        Glyphs::Kind k;
        if (SidebarLayout::glyphOf(id, &k))
        {
            Glyphs::draw(p, k, box, color, bg);
            return;
        }
        if (!fileIconPm.isNull())
        {
            const QSizeF sz = QSizeF(fileIconPm.size()) / fileIconPm.devicePixelRatio();
            p.drawPixmap(QPointF(box.center().x() - sz.width() / 2, box.center().y() - sz.height() / 2), fileIconPm);
            return;
        }
        // Значок возьмётся из файла уже в меню; здесь — условный: окно (или глобус для ссылки)
        const bool web = custom && Config::isWebLink(custom->path);
        Glyphs::draw(p, web ? Glyphs::Kind::Globe : Glyphs::Kind::Window, box, color, bg);
    }

    // ---------- строка списка ----------

    constexpr int kRowH = 48;
}

// Строка списка: ручка перетаскивания, значок, название, кнопки и переключатель «показывать».
class SideRow : public DragRow
{
public:
    SideRow(const SideEntry& entry, SidebarEditor* owner)
        : DragRow(SidebarLayout::title(entry.id), 12, 22, owner), m_id(entry.id), m_owner(owner)
    {
        setFixedHeight(kRowH);
        onMoved = [this](int from, int to) { m_owner->moveRow(from, to); };
        const bool fixed = SidebarLayout::isFixed(entry.id);
        const bool spacer = entry.id == SidebarLayout::IdSpacer;
        const SideCustom* custom = SidebarLayout::isCustom(entry.id) ? SidebarLayout::customOf(entry.id) : nullptr;
        m_visible = entry.visible;
        m_title = SidebarLayout::title(entry.id);
        if (spacer)
            m_sub = TXT("Всё выше — у верхнего края панели, всё ниже — у нижнего");
        else if (entry.id == SidebarLayout::IdPower)
            m_sub = TXT("Скрыть нельзя: выключение и перезагрузка должны быть под рукой");
        else if (entry.id == SidebarLayout::IdSettings)
            m_sub = TXT("Скрыть нельзя: через эту кнопку открываются настройки");
        else if (entry.id == SidebarLayout::IdClipboard)
            m_sub = TXT("Спрячется вместе с виджетом «Буфер обмена»; нужна включённая история буфера");
        else if (SidebarLayout::isFolder(entry.id))
            m_sub = TXT("Папка быстрого доступа");
        else if (custom)
            m_sub = Config::isWebLink(custom->path) ? custom->path : QDir::toNativeSeparators(custom->path);
        if (!SidebarLayout::widgetAllows(entry.id))
            m_sub = TXT("Скрыта: парный виджет выключен (Настройки → Виджеты)");
        else if (entry.id == SidebarLayout::IdClipboard && entry.visible && !Settings::get().clipboardHistory)
            m_sub = TXT("Сейчас скрыта: история буфера выключена (Настройки → Виджеты → Буфер обмена)");
        if (custom && custom->glyph.isEmpty())
            m_icon = fileIcon(custom->icon, custom->path, 22, devicePixelRatioF());

        auto* h = new QHBoxLayout(this);
        h->setContentsMargins(0, 0, 8, 0);
        h->setSpacing(0);
        h->addSpacing(66);
        h->addStretch(1);
        m_controls = new QWidget;
        auto* c = new QHBoxLayout(m_controls);
        c->setContentsMargins(0, 0, 0, 0);
        c->setSpacing(2);
        if (custom)
        {
            m_edit = flatButton(QStringLiteral("✎"), TXT("Изменить кнопку"));
            m_remove = flatButton(QStringLiteral("✕"), TXT("Удалить кнопку"));
            c->addWidget(m_edit);
            c->addWidget(m_remove);
        }
        c->addSpacing(10);
        m_toggle = new Toggle;
        m_toggle->setStateText(false);
        m_toggle->setChecked(entry.visible);
        m_toggle->setToolTip(TXT("Показывать на панели"));
        QSizePolicy sp = m_toggle->sizePolicy();
        sp.setRetainSizeWhenHidden(true);
        m_toggle->setSizePolicy(sp);
        if (fixed)
        {
            m_toggle->setChecked(true);
            m_toggle->setEnabled(false);
        }
        c->addWidget(m_toggle);
        if (fixed)
            m_toggle->setVisible(!spacer);   // только после addWidget: без родителя показался бы отдельным окошком посреди экрана
        h->addWidget(m_controls);

        // Диктору: что именно двигаем, меняем или показываем
        const auto name = [this](QWidget* b, const QString& what) {
            if (b)
                b->setAccessibleName(what + QStringLiteral(": ") + m_title);
        };
        name(m_edit, TXT("Изменить кнопку"));
        name(m_remove, TXT("Удалить кнопку"));
        name(m_toggle, TXT("Показывать на панели"));
        m_toggle->setAccessibleDescription(m_sub);

        connect(m_toggle, &QAbstractButton::toggled, this, [this](bool on) {
            m_visible = on;
            update();
            m_owner->setVisibleAt(m_owner->indexOf(this), on);
        });
        if (m_edit)
            connect(m_edit, &QToolButton::clicked, this, [this] { m_owner->editCustom(m_id); });
        if (m_remove)
            connect(m_remove, &QToolButton::clicked, this, [this] { m_owner->removeCustom(m_id); });
    }

    QString id() const { return m_id; }

protected:
    // Пояснение переносится, строка растёт по тексту. Адрес своей кнопки — одной строкой с многоточием в середине
    void resizeEvent(QResizeEvent* e) override
    {
        QWidget::resizeEvent(e);
        int h = kRowH;
        if (!m_sub.isEmpty() && !SidebarLayout::isCustom(m_id))
        {
            const QFontMetrics tm(SetUi::font(SetUi::Font::RowTitle)), sm(SetUi::font(SetUi::Font::Small));
            const int w = qMax(20, width() - 8 - m_controls->sizeHint().width() - 10 - 70);
            h = qMax(h, tm.height() + 1 + sm.boundingRect(QRect(0, 0, w, 1000), Qt::TextWordWrap, m_sub).height() + 12);
        }
        if (h == height())
            return;
        setFixedHeight(h);
        for (QWidget* w = parentWidget(); w; w = w->parentWidget())
            if (auto* page = qobject_cast<SettingsPage*>(w))
                return page->refit();
    }

    void paintEvent(QPaintEvent*) override
    {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        const Palette& pl = pal();
        paintBase(p);

        // Значок
        const QRectF box(38, height() / 2.0 - 12, 24, 24);
        const SideCustom* custom = SidebarLayout::isCustom(m_id) ? SidebarLayout::customOf(m_id) : nullptr;
        if (m_id == SidebarLayout::IdSpacer)
        {
            QPen dash(pl.disabledText, 1.5, Qt::DashLine);
            dash.setCapStyle(Qt::RoundCap);
            p.setPen(dash);
            p.drawLine(QPointF(box.left() + 2, box.center().y()), QPointF(box.right() - 2, box.center().y()));
        }
        else
            drawButtonGlyph(p, m_id, custom, m_icon, box, glyphColor(m_visible), pl.card);

        // Название и пояснение
        const int textLeft = 70;
        const int textRight = qMax(textLeft + 20, m_controls->geometry().left() - 10);
        const QRect tr(textLeft, 0, textRight - textLeft, height());
        const QFont tf = SetUi::font(SetUi::Font::RowTitle), sf = SetUi::font(SetUi::Font::Small);
        const QFontMetrics tm(tf), sm(sf);
        const bool wrap = !SidebarLayout::isCustom(m_id);
        const int subH = m_sub.isEmpty() ? 0 : wrap ? sm.boundingRect(QRect(0, 0, tr.width(), 1000), Qt::TextWordWrap, m_sub).height() : sm.height();
        const int blockH = tm.height() + (m_sub.isEmpty() ? 0 : subH + 1);
        int y = (height() - blockH) / 2;
        p.setFont(tf);
        p.setPen(m_visible ? pl.text : pl.disabledText);
        p.drawText(QRect(tr.left(), y, tr.width(), tm.height()), Qt::AlignLeft | Qt::AlignVCenter,
                   tm.elidedText(m_title, Qt::ElideRight, tr.width()));
        if (!m_sub.isEmpty())
        {
            y += tm.height() + 1;
            p.setFont(sf);
            p.setPen(m_visible ? pl.subText : pl.disabledText);
            if (wrap)
                p.drawText(QRect(tr.left(), y, tr.width(), subH), Qt::AlignLeft | Qt::AlignTop | Qt::TextWordWrap, m_sub);
            else
                p.drawText(QRect(tr.left(), y, tr.width(), subH), Qt::AlignLeft | Qt::AlignVCenter,
                           sm.elidedText(m_sub, Qt::ElideMiddle, tr.width()));
        }
    }

private:
    QString m_id, m_title, m_sub;
    SidebarEditor* m_owner;
    QPixmap m_icon;
    QWidget* m_controls = nullptr;
    QToolButton *m_edit = nullptr, *m_remove = nullptr;
    Toggle* m_toggle = nullptr;
    bool m_visible = true;
};

// ---------- диалог «своя кнопка» ----------

namespace
{
    // Кнопка выбора значка в диалоге: значок из набора или широкая «таблетка» с подписью
    class GlyphChoice : public QAbstractButton
    {
    public:
        GlyphChoice(const QString& glyphName, const QString& text = {}) : m_glyph(glyphName)
        {
            setCheckable(true);
            setCursor(Qt::PointingHandCursor);
            setText(text);
            m_hasGlyph = !glyphName.isEmpty() && Glyphs::fromName(glyphName, &m_kind);
            setFocusPolicy(Qt::StrongFocus);
        }
        QString glyph() const { return m_glyph; }
        QSize sizeHint() const override
        {
            return text().isEmpty() ? QSize(34, 34) : QSize(fontMetrics().horizontalAdvance(text()) + 28, 34);
        }

    protected:
        void paintEvent(QPaintEvent*) override
        {
            QPainter p(this);
            p.setRenderHint(QPainter::Antialiasing);
            const Palette& pl = pal();
            const QRectF r = QRectF(rect()).adjusted(1, 1, -1, -1);
            p.setPen(QPen(isChecked() ? pl.accentFill : pl.controlBorder, 1));
            p.setBrush(isChecked() ? pl.accentFill : underMouse() ? pl.controlHover : pl.control);
            p.drawRoundedRect(r, 7, 7);
            if (m_hasGlyph)
                Glyphs::draw(p, m_kind, QRectF(r.center().x() - 10, r.center().y() - 10, 20, 20),
                             isChecked() ? pl.onAccent : pl.text, isChecked() ? pl.accentFill : pl.control);
            else
            {
                p.setFont(SetUi::font(SetUi::Font::Body));
                p.setPen(isChecked() ? pl.onAccent : pl.subText);
                p.drawText(rect(), Qt::AlignCenter, text());
            }
            if (hasFocus())
                SetUi::drawFocusRing(p, r, 6);
        }
        void enterEvent(QEnterEvent*) override { update(); }
        void leaveEvent(QEvent*) override { update(); }

    private:
        QString m_glyph;
        Glyphs::Kind m_kind = Glyphs::Kind::Window;
        bool m_hasGlyph = false;
    };

    // Как будет выглядеть значок кнопки
    class IconBox : public QWidget
    {
    public:
        IconBox()
        {
            setFixedSize(48, 48);
        }
        void setContent(const QString& glyph, const QPixmap& pm, bool web)
        {
            m_glyph = glyph;
            m_pm = pm;
            m_web = web;
            update();
        }

    protected:
        void paintEvent(QPaintEvent*) override
        {
            QPainter p(this);
            p.setRenderHint(QPainter::Antialiasing);
            const Palette& pl = pal();
            p.setPen(QPen(pl.controlBorder, 1));
            p.setBrush(pl.control);
            p.drawRoundedRect(QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5), 9, 9);
            const QRectF box(rect().center().x() - 11, rect().center().y() - 11, 22, 22);
            Glyphs::Kind k;
            if (Glyphs::fromName(m_glyph, &k))
                Glyphs::draw(p, k, box, pl.text, pl.control);
            else if (!m_pm.isNull())
            {
                const QSizeF sz = QSizeF(m_pm.size()) / m_pm.devicePixelRatio();
                p.drawPixmap(QPointF(rect().center().x() - sz.width() / 2.0, rect().center().y() - sz.height() / 2.0), m_pm);
            }
            else
                Glyphs::draw(p, m_web ? Glyphs::Kind::Globe : Glyphs::Kind::Window, box, pl.subText, pl.control);
        }

    private:
        QString m_glyph;
        QPixmap m_pm;
        bool m_web = false;
    };

    class CustomButtonDialog : public Ask::Window
    {
    public:
        CustomButtonDialog(const SideCustom& init, bool isNew, QWidget* parent)
            : Ask::Window(parent, isNew ? TXT("Новая кнопка") : TXT("Изменить кнопку")), m_result(init)
        {
            setModal(true);
            setMinimumWidth(500);
            // Поля прокручиваются, кнопки всегда на виду: на низком экране окно целиком не помещается
            auto* scroll = new QScrollArea;
            scroll->setWidgetResizable(true);
            scroll->setFrameShape(QFrame::NoFrame);
            scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
            scroll->setStyleSheet(QStringLiteral("QScrollArea, QWidget#fields { background: transparent; }"));
            auto* fields = new QWidget;
            fields->setObjectName(QStringLiteral("fields"));
            auto* root = new QVBoxLayout(fields);
            root->setContentsMargins(0, 0, 0, 0);
            root->setSpacing(8);

            auto field = [&](const QString& label, QWidget* w, const QString& hint = {}) {
                auto* l = new QLabel(label);
                l->setFont(SetUi::font(SetUi::Font::RowTitle));
                auto* edit = qobject_cast<QLineEdit*>(w);
                (edit ? edit : w->findChild<QLineEdit*>())->setAccessibleName(label);
                if (root->count())
                    root->addSpacing(6); // подпись ближе к своему полю, чем к чужому
                root->addWidget(l);
                root->addWidget(w);
                if (!hint.isEmpty())
                {
                    auto* h = new QLabel(hint);
                    h->setObjectName(QStringLiteral("sub"));
                    h->setFont(SetUi::font(SetUi::Font::Small));
                    h->setWordWrap(true);
                    root->addWidget(h);
                }
            };

            m_name = new QLineEdit(init.name);
            m_name->setPlaceholderText(TXT("Например, Блокнот"));
            field(TXT("Название"), m_name);

            m_path = new QLineEdit(init.path);
            m_path->setPlaceholderText(TXT("Программа, папка или ссылка (https://…)"));
            auto* pickExe = actionButton(TXT("Программа…"));
            auto* pickDir = actionButton(TXT("Папка…"));
            auto* pathRow = new QWidget;
            auto* ph = new QHBoxLayout(pathRow);
            ph->setContentsMargins(0, 0, 0, 0);
            ph->setSpacing(8);
            ph->addWidget(m_path, 1);
            ph->addWidget(pickExe);
            ph->addWidget(pickDir);
            field(TXT("Что открывать"), pathRow, TXT("Нажатие на кнопку запустит программу, откроет папку или сайт."));

            m_args = new QLineEdit(init.args);
            m_args->setPlaceholderText(TXT("Необязательно"));
            field(TXT("Параметры запуска"), m_args);

            m_tip = new QLineEdit(init.tip);
            m_tip->setPlaceholderText(TXT("Пусто — покажется название"));
            field(TXT("Подсказка при наведении"), m_tip);

            // Значок: из файла (по умолчанию) или из набора
            auto* iconLabel = new QLabel(TXT("Значок"));
            iconLabel->setFont(SetUi::font(SetUi::Font::RowTitle));
            root->addSpacing(6);
            root->addWidget(iconLabel);
            auto* iconRow = new QWidget;
            auto* ih = new QHBoxLayout(iconRow);
            ih->setContentsMargins(0, 0, 0, 0);
            ih->setSpacing(12);
            m_box = new IconBox;
            ih->addWidget(m_box, 0, Qt::AlignTop);
            auto* choices = new QWidget;
            auto* cv = new QVBoxLayout(choices);
            cv->setContentsMargins(0, 0, 0, 0);
            cv->setSpacing(6);
            m_group = new QButtonGroup(this);
            m_group->setExclusive(true);
            auto* fileChoice = new GlyphChoice(QString(), TXT("Значок программы или файла"));
            m_group->addButton(fileChoice);
            cv->addWidget(fileChoice, 0, Qt::AlignLeft);
            auto* grid = new QGridLayout;
            grid->setSpacing(4);
            const auto kinds = Glyphs::customKinds();
            for (int i = 0; i < kinds.size(); ++i)
            {
                auto* g = new GlyphChoice(Glyphs::name(kinds[i]));
                m_group->addButton(g);
                grid->addWidget(g, i / 8, i % 8);
            }
            cv->addLayout(grid);
            ih->addWidget(choices, 1);
            root->addWidget(iconRow);

            m_iconFile = new QLineEdit(init.icon);
            m_iconFile->setAccessibleName(TXT("Файл значка"));
            m_iconFile->setPlaceholderText(TXT("Файл значка: .ico, .exe или ярлык (необязательно)"));
            auto* pickIcon = actionButton(TXT("Выбрать…"));
            m_iconRow = new QWidget;
            auto* fh = new QHBoxLayout(m_iconRow);
            fh->setContentsMargins(0, 0, 0, 0);
            fh->setSpacing(8);
            fh->addWidget(m_iconFile, 1);
            fh->addWidget(pickIcon);
            root->addWidget(m_iconRow);
            m_iconHint = new QLabel(TXT("Если файл значка не указан, берётся значок того, что открывает кнопка."));
            m_iconHint->setObjectName(QStringLiteral("sub"));
            m_iconHint->setFont(SetUi::font(SetUi::Font::Small));
            m_iconHint->setWordWrap(true);
            root->addWidget(m_iconHint);

            // Кнопки
            auto* buttons = new QWidget;
            auto* bh = new QHBoxLayout(buttons);
            bh->setContentsMargins(0, 8, 0, 0);
            m_why = new QLabel(TXT("Укажите, что открывать"));
            m_why->setObjectName(QStringLiteral("sub"));
            m_why->setFont(SetUi::font(SetUi::Font::Small));
            bh->addWidget(m_why, 1);
            auto* cancel = actionButton(TXT("Отмена"));
            m_ok = actionButton(TXT("Сохранить"), true);
            m_ok->setDefault(true);
            bh->addWidget(m_ok);
            bh->addWidget(cancel);
            root->addStretch(1);
            scroll->setWidget(fields);
            body()->addWidget(scroll, 1);
            body()->addWidget(buttons);

            // Начальный выбор значка
            const QString g = init.glyph;
            bool found = false;
            for (QAbstractButton* b : m_group->buttons())
                if (static_cast<GlyphChoice*>(b)->glyph() == g)
                {
                    b->setChecked(true);
                    found = true;
                    break;
                }
            if (!found)
                fileChoice->setChecked(true);

            m_timer = new QTimer(this);
            m_timer->setSingleShot(true);
            m_timer->setInterval(250);
            connect(m_timer, &QTimer::timeout, this, [this] { refreshPreview(); });
            connect(m_path, &QLineEdit::textChanged, this, [this] { changed(); });
            connect(m_iconFile, &QLineEdit::textChanged, this, [this] { changed(); });
            connect(m_group, &QButtonGroup::buttonToggled, this, [this](QAbstractButton*, bool on) {
                if (on)
                    changed();
            });
            connect(cancel, &QPushButton::clicked, this, &QDialog::reject);
            connect(m_ok, &QPushButton::clicked, this, &QDialog::accept);
            connect(pickExe, &QPushButton::clicked, this, [this] {
                const QString f = QFileDialog::getOpenFileName(this, TXT("Что открывать"), QString(),
                                                               TXT("Программы и файлы") + QStringLiteral(" (*.*)"));
                if (!f.isEmpty())
                    setTarget(f);
            });
            connect(pickDir, &QPushButton::clicked, this, [this] {
                const QString d = QFileDialog::getExistingDirectory(this, TXT("Что открывать"));
                if (!d.isEmpty())
                    setTarget(d);
            });
            connect(pickIcon, &QPushButton::clicked, this, [this] {
                const QString f = QFileDialog::getOpenFileName(this, TXT("Файл значка"), QString(),
                                                               TXT("Значки и программы") + QStringLiteral(" (*.ico *.exe *.lnk *.dll)"));
                if (!f.isEmpty())
                    m_iconFile->setText(QDir::toNativeSeparators(f));
            });
            changed();
            refreshPreview();
            fields->ensurePolished();
            const int chrome = 116; // заголовок, кнопки и поля окна
            m_name->setFocus();
            resize(500, qMin(fields->sizeHint().height() + chrome, screen()->availableGeometry().height() - 32));
        }

        SideCustom result() const { return m_result; }

    protected:
        void accept() override
        {
            SideCustom c = m_result;
            c.path = m_path->text().trimmed();
            c.args = m_args->text().trimmed();
            c.tip = m_tip->text().trimmed();
            c.name = m_name->text().trimmed();
            if (c.name.isEmpty())
            {
                // Название не ввели — берём по тому, что открывается (имя файла, папки или сайта)
                c.name = Config::isWebLink(c.path) ? Config::itemFromUrl(c.path).name : Config::itemFromPath(c.path).name;
            }
            const QString glyph = selectedGlyph();
            c.glyph = glyph;
            c.icon = glyph.isEmpty() ? m_iconFile->text().trimmed() : QString();
            m_result = c;
            QDialog::accept();
        }

    private:
        QString selectedGlyph() const
        {
            auto* b = static_cast<GlyphChoice*>(m_group->checkedButton());
            return b ? b->glyph() : QString();
        }
        void setTarget(const QString& path)
        {
            const QString native = QDir::toNativeSeparators(path);
            m_path->setText(native);
            if (m_name->text().trimmed().isEmpty())
                m_name->setText(Config::itemFromPath(path).name);
        }
        void changed()
        {
            const bool fileMode = selectedGlyph().isEmpty();
            m_iconRow->setVisible(fileMode);
            m_iconHint->setVisible(fileMode);
            m_ok->setEnabled(!m_path->text().trimmed().isEmpty());
            m_why->setVisible(!m_ok->isEnabled());
            m_timer->start(); // значок у Windows спрашиваем не на каждую букву
            const QString g = selectedGlyph();
            if (!g.isEmpty())
                m_box->setContent(g, {}, false);
        }
        void refreshPreview()
        {
            const QString g = selectedGlyph();
            if (!g.isEmpty())
            {
                m_box->setContent(g, {}, false);
                return;
            }
            const QString target = m_path->text().trimmed();
            m_box->setContent(QString(), fileIcon(m_iconFile->text().trimmed(), target, 22, devicePixelRatioF()), Config::isWebLink(target));
        }

        SideCustom m_result;
        QLineEdit *m_name = nullptr, *m_path = nullptr, *m_args = nullptr, *m_tip = nullptr, *m_iconFile = nullptr;
        QButtonGroup* m_group = nullptr;
        IconBox* m_box = nullptr;
        QWidget* m_iconRow = nullptr;
        QLabel* m_iconHint = nullptr;
        QPushButton* m_ok = nullptr;
        QLabel* m_why = nullptr;
        QTimer* m_timer = nullptr;
    };
}

// ---------- SidebarEditor ----------

SidebarEditor::SidebarEditor(QWidget* parent) : QWidget(parent)
{
    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(8);
    auto* host = new QWidget;
    m_list = new QVBoxLayout(host);
    m_list->setContentsMargins(0, 0, 0, 0);
    m_list->setSpacing(0);
    root->addWidget(host);

    auto* bar = new QWidget;
    auto* bh = new QHBoxLayout(bar);
    bh->setContentsMargins(0, 4, 0, 0);
    bh->setSpacing(10);
    m_addBtn = actionButton(TXT("Добавить свою кнопку…"));
    m_counter = new QLabel;
    m_counter->setObjectName(QStringLiteral("sub"));
    m_counter->setFont(SetUi::font(SetUi::Font::Small));
    auto* reset = actionButton(TXT("По умолчанию"));
    bh->addWidget(m_addBtn);
    bh->addWidget(m_counter, 1);
    bh->addWidget(reset);
    root->addWidget(bar);

    connect(m_addBtn, &QPushButton::clicked, this, [this] { addCustom(); });
    connect(reset, &QPushButton::clicked, this, [this] { resetAll(); });
    reload();
}

void SidebarEditor::reload()
{
    m_entries = SidebarLayout::effective();
    rebuild();
}

void SidebarEditor::rebuild()
{
    for (SideRow* r : m_rows)
    {
        m_list->removeWidget(r);
        r->hide();
        r->deleteLater();
    }
    m_rows.clear();
    for (const SideEntry& e : m_entries)
    {
        auto* row = new SideRow(e, this);
        m_list->addWidget(row);
        row->show();
        m_rows.append(row);
    }
    updateCounter();
}

void SidebarEditor::updateCounter()
{
    const int n = int(Settings::get().sideCustom.size());
    m_counter->setText(TXT("Своих кнопок: %1 из %2").arg(n).arg(SidebarLayout::MaxCustom));
    m_addBtn->setEnabled(n < SidebarLayout::MaxCustom);
    m_addBtn->setToolTip(n < SidebarLayout::MaxCustom ? QString() : TXT("Больше восьми своих кнопок не поместится на панели"));
}

int SidebarEditor::indexOf(const SideRow* row) const
{
    return int(m_rows.indexOf(const_cast<SideRow*>(row)));
}

void SidebarEditor::moveRow(int from, int to)
{
    if (from < 0 || to < 0 || from >= m_entries.size() || to >= m_entries.size() || from == to)
        return;
    m_entries.move(from, to);
    rebuild();
    commit();
}

void SidebarEditor::setVisibleAt(int index, bool on)
{
    if (index < 0 || index >= m_entries.size() || SidebarLayout::isFixed(m_entries[index].id))
        return;
    m_entries[index].visible = on;
    commit();
}

void SidebarEditor::commit()
{
    Settings& s = Settings::get();
    s.sideLayout = m_entries;
    // Вернули всё как по умолчанию — в файле лишнего не держим
    if (s.sideCustom.isEmpty() && SidebarLayout::resolve(m_entries) == SidebarLayout::defaults())
        s.sideLayout.clear();
    updateCounter();
    if (onEdited)
        onEdited();
}

void SidebarEditor::addCustom()
{
    if (Settings::get().sideCustom.size() >= SidebarLayout::MaxCustom)
        return;
    SideCustom c;
    c.id = SidebarLayout::newCustomId();
    CustomButtonDialog dlg(c, true, window());
    if (dlg.exec() != QDialog::Accepted)
        return;
    Settings::get().sideCustom.append(dlg.result());
    m_entries = SidebarLayout::resolve(m_entries); // новая кнопка встаёт на своё место: перед «Темой»
    rebuild();
    commit();
}

void SidebarEditor::editCustom(const QString& id)
{
    Settings& s = Settings::get();
    for (SideCustom& c : s.sideCustom)
        if (SidebarLayout::customId(c) == id)
        {
            CustomButtonDialog dlg(c, false, window());
            if (dlg.exec() != QDialog::Accepted)
                return;
            c = dlg.result();
            rebuild();
            commit();
            return;
        }
}

void SidebarEditor::removeCustom(const QString& id)
{
    Settings& s = Settings::get();
    for (int i = 0; i < s.sideCustom.size(); ++i)
        if (SidebarLayout::customId(s.sideCustom[i]) == id)
        {
            const QString name = s.sideCustom[i].name;
            if (!Ask::confirm(window(), TXT("Удалить кнопку"), TXT("Удалить свою кнопку «%1» с панели?").arg(name), TXT("Удалить"), Ask::Kind::Danger))
                return;
            s.sideCustom.removeAt(i);
            m_entries = SidebarLayout::resolve(m_entries);
            rebuild();
            commit();
            return;
        }
}

void SidebarEditor::resetAll()
{
    Settings& s = Settings::get();
    if (!s.sideCustom.isEmpty()
        && !Ask::confirm(window(), TXT("По умолчанию"),
                                 TXT("Вернуть панель к виду по умолчанию? Свои кнопки (%1) будут удалены.").arg(s.sideCustom.size()), TXT("Сбросить"), Ask::Kind::Danger))
        return;
    s.sideLayout.clear();
    s.sideCustom.clear();
    reload();
    if (onEdited)
        onEdited();
}

// ---------- метрики ----------

namespace
{
    class Chip : public QAbstractButton
    {
    public:
        explicit Chip(const QString& text)
        {
            setText(text);
            setCheckable(true);
            setCursor(Qt::PointingHandCursor);
            setFocusPolicy(Qt::StrongFocus);
        }
        QSize sizeHint() const override { return QSize(fontMetrics().horizontalAdvance(text()) + 34, 34); }
        QSize minimumSizeHint() const override { return sizeHint(); }

    protected:
        void paintEvent(QPaintEvent*) override
        {
            QPainter p(this);
            p.setRenderHint(QPainter::Antialiasing);
            const Palette& pl = pal();
            const QRectF r = QRectF(rect()).adjusted(2.5, 2.5, -2.5, -2.5); // вокруг — место под кольцо фокуса
            const bool on = isChecked();
            p.setPen(QPen(!isEnabled() ? (on ? pl.disabledText : pl.divider) : on ? pl.accentFill : pl.controlBorder, 1));
            p.setBrush(!isEnabled() ? Qt::NoBrush : on ? QBrush(pl.accentFill) : QBrush(underMouse() ? pl.controlHover : pl.control));
            p.drawRoundedRect(r, r.height() / 2, r.height() / 2);
            p.setFont(SetUi::font(SetUi::Font::Body));
            p.setPen(!isEnabled() ? pl.disabledText : on ? pl.onAccent : pl.text);
            p.drawText(rect(), Qt::AlignCenter, text());
            if (hasFocus())
                SetUi::drawFocusRing(p, r, r.height() / 2);
        }
        void enterEvent(QEnterEvent*) override { update(); }
        void leaveEvent(QEvent*) override { update(); }
    };
}

MetricChips::MetricChips(QWidget* parent) : MetricChips({TXT("ЦП"), TXT("ОЗУ"), TXT("ГП"), TXT("Диск C"), TXT("ВП")}, parent)
{
}

MetricChips::MetricChips(const QStringList& names, QWidget* parent) : QWidget(parent)
{
    auto* h = new QGridLayout(this);
    h->setContentsMargins(0, 0, 0, 0);
    h->setSpacing(2);
    const int cols = names.size() > 5 ? 3 : 5; // больше пяти — в две строки
    if (names.size() > 5)
        h->setColumnStretch(cols, 1);
    for (int i = 0; i < names.size(); ++i)
    {
        auto* c = new Chip(names[i]);
        m_chips.append(c);
        h->addWidget(c, i / cols, i % cols);
        connect(c, &QAbstractButton::toggled, this, [this] {
            if (onChanged)
                onChanged(mask());
        });
    }
}

int MetricChips::mask() const
{
    int m = 0;
    for (int i = 0; i < m_chips.size(); ++i)
        if (m_chips[i]->isChecked())
            m |= 1 << i;
    return m;
}

void MetricChips::setMask(int mask)
{
    for (int i = 0; i < m_chips.size(); ++i)
    {
        const bool on = (mask >> i) & 1;
        if (m_chips[i]->isChecked() != on)
        {
            QSignalBlocker b(m_chips[i]);
            m_chips[i]->setChecked(on);
            m_chips[i]->update();
        }
    }
}

// ---------- эскиз ----------

void SideFramePreview::paintPreview(QPainter& p, const QRectF& r)
{
    paintWallpaper(p, r);
    const Look l = look();
    const Settings& s = Settings::get();
    const qreal u = r.width() / 240.0;
    const QRectF M = r.adjusted(8 * u, 7 * u, -8 * u, -7 * u);
    const qreal rad = qMin<qreal>(l.radius * u, 10 * u);
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(l.border.alpha() ? QPen(l.border, 1) : Qt::NoPen);
    p.setBrush(l.panel);
    p.drawRoundedRect(M, rad, rad);

    // Кнопки боковой панели: как в меню — верхние (до разделителя) сверху, остальные снизу
    QList<QString> top, bottom;
    bool after = false;
    for (const SideEntry& e : SidebarLayout::effective())
    {
        if (e.id == SidebarLayout::IdSpacer)
        {
            after = true;
            continue;
        }
        if (!e.visible || !SidebarLayout::widgetAllows(e.id) || (e.id == SidebarLayout::IdClipboard && !s.clipboardHistory))
            continue;
        const bool known = SidebarLayout::isCustom(e.id) ? SidebarLayout::customOf(e.id) != nullptr
                           : SidebarLayout::isFolder(e.id) ? SidebarLayout::folderOf(e.id) != nullptr
                                                           : true;
        if (known)
            (after ? bottom : top).append(e.id);
    }
    const qreal sw = 26 * u;
    const int n = int(top.size() + bottom.size());
    const qreal step = qMin(15 * u, (M.height() - 10 * u) / qMax(1, n));
    const qreal box = step * 0.74;
    QColor ink = l.text;
    ink.setAlpha(190);
    auto drawBtn = [&](const QString& id, qreal cy, int colorIndex) {
        const QRectF b(M.left() + sw / 2 - box / 2, cy - box / 2, box, box);
        Glyphs::Kind k;
        if (SidebarLayout::glyphOf(id, &k))
            Glyphs::draw(p, k, b, ink, l.panel);
        else
        {
            // Значок из файла — условный цветной квадратик
            p.setPen(Qt::NoPen);
            p.setBrush(stubColor(colorIndex + 2));
            p.drawRoundedRect(b.adjusted(box * 0.15, box * 0.15, -box * 0.15, -box * 0.15), box * 0.2, box * 0.2);
        }
    };
    for (int i = 0; i < top.size(); ++i)
        drawBtn(top[i], M.top() + 5 * u + step * (i + 0.5), i);
    for (int i = 0; i < bottom.size(); ++i)
        drawBtn(bottom[i], M.bottom() - 5 * u - step * (bottom.size() - i - 0.5), i + 3);
    p.setPen(QPen(withAlpha(l.text, 26), 1));
    p.drawLine(QPointF(M.left() + sw, M.top() + 4 * u), QPointF(M.left() + sw, M.bottom() - 4 * u));

    // Нижняя строка: высота у каждого стиля своя, выключена — места нет
    const qreal barH = s.statusBar ? Skin::current().statusBarHeight() * u * 0.46 : 0;
    const qreal cx = M.left() + sw + 5 * u;
    const qreal cr = M.right() - 6 * u;
    p.setPen(Qt::NoPen);
    p.setBrush(withAlpha(l.text, 38));
    p.drawRoundedRect(QRectF(cx, M.top() + 6 * u, qMin(95 * u, (cr - cx) * 0.5), 9 * u), 4.5 * u, 4.5 * u);
    const QRectF grp(cx, M.top() + 20 * u, cr - cx, M.bottom() - barH - 4 * u - (M.top() + 20 * u));
    p.setBrush(l.group);
    p.drawRoundedRect(grp, 4 * u, 4 * u);
    {
        const int cols = 6;
        const qreal cell = qMin((grp.width() - 8 * u) / cols, 22 * u);
        const int rows = qMax(1, int((grp.height() - 4 * u) / cell));
        for (int i = 0; i < cols * rows && i < 24; ++i)
            paintTile(p, QRectF(grp.left() + 4 * u + (i % cols) * cell, grp.top() + 4 * u + (i / cols) * cell, cell - 3 * u, cell - 3 * u),
                      l, stubColor(i), false, 0);
    }

    // Содержимое нижней строки
    if (s.statusBar)
    {
        const QRectF bar(cx, M.bottom() - barH, cr - cx, barH);
        p.setPen(QPen(withAlpha(l.text, 30), 1));
        p.drawLine(QPointF(bar.left(), bar.top()), QPointF(bar.right(), bar.top()));
        QFont f = SetUi::font(SetUi::Font::Small);
        f.setPixelSize(qMax(6, qRound(6.6 * u)));
        p.setFont(f);
        const QFontMetrics fm(f);
        qreal right = bar.right() - 2 * u;
        auto textRight = [&](const QString& t, const QColor& c) {
            const qreal w = fm.horizontalAdvance(t);
            p.setPen(c);
            p.drawText(QRectF(right - w, bar.top(), w, bar.height()), Qt::AlignCenter, t);
            right -= w + 7 * u;
        };
        if (s.statusVersion)
            textRight(QStringLiteral("v") + Updater::currentVersion(), withAlpha(l.subText, 200));
        if (s.statusClock)
        {
            const QLocale loc = Lang::locale();
            const QDate d(2026, 12, 13);
            textRight(loc.toString(d, QStringLiteral("ddd, d MMM")) + QStringLiteral("  ") + loc.toString(QTime(18, 56), QLocale::ShortFormat),
                      withAlpha(l.subText, 200));
        }
        const qreal leftLimit = right;
        qreal x = bar.left() + 3 * u;
        if (s.systemMonitor && s.monitorMetrics)
        {
            QStringList parts;
            if (s.monitorMetrics & 1) parts << TXT("ЦП %1%").arg(7);
            if (s.monitorMetrics & 2) parts << TXT("ОЗУ %1 / %2 ГБ").arg(QStringLiteral("9,8"), QStringLiteral("32"));
            if (s.monitorMetrics & 4) parts << TXT("ГП %1%").arg(12);
            if (s.monitorMetrics & 16) parts << TXT("ВП %1 / %2 ГБ").arg(QStringLiteral("8,1"), QStringLiteral("16"));
            if (s.monitorMetrics & 8) parts << TXT("C: %1 ГБ свободно").arg(512);
            const QString line = fm.elidedText(parts.join(QStringLiteral(" · ")), Qt::ElideRight, int(leftLimit - x - 4 * u));
            p.setPen(withAlpha(l.subText, 220));
            p.drawText(QRectF(x, bar.top(), leftLimit - x, bar.height()), Qt::AlignLeft | Qt::AlignVCenter, line);
        }
        else if (s.statusTip)
        {
            // Название и путь плитки под курсором — две полоски
            p.setPen(Qt::NoPen);
            p.setBrush(withAlpha(l.text, 150));
            const qreal bh = qMax(2.0, 3.2 * u);
            p.drawRoundedRect(QRectF(x, bar.center().y() - bh / 2, 26 * u, bh), bh / 2, bh / 2);
            p.setBrush(withAlpha(l.text, 70));
            p.drawRoundedRect(QRectF(x + 31 * u, bar.center().y() - bh / 2, 40 * u, bh), bh / 2, bh / 2);
        }
    }

    // Что сейчас настраивается
    const QColor mark = withAlpha(l.accent.lightnessF() < 0.6 ? l.accent.lighter(165) : l.accent, 220);
    p.setPen(QPen(mark, qMax(1.0, u), Qt::DashLine));
    p.setBrush(Qt::NoBrush);
    if (variant() == 1)
        p.drawRoundedRect(QRectF(M.left() + sw + 2 * u, M.bottom() - qMax(barH, 3 * u) - 3 * u, M.width() - sw - 4 * u, qMax(barH, 3 * u) + 1.5 * u), 3 * u, 3 * u);
    else
        p.drawRoundedRect(QRectF(M.left() + 2 * u, M.top() + 2 * u, sw - 3 * u, M.height() - 4 * u), 3 * u, 3 * u);
}
