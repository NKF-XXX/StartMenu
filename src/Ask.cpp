#include "Ask.h"
#include "Config.h"
#include "Lang.h"
#include "Shell.h"
#include "Theme.h"
#include "settings/Components.h"

#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMouseEvent>
#include <QPainter>
#include <QPushButton>
#include <QVBoxLayout>
#include <QWindow>

namespace Ask
{
Window::Window(QWidget* parent, const QString& title, const QString& css) : QDialog(parent)
{
    using namespace SetUi;
    // Меню и панель поверх всех окон — наше окно не должно оказаться под ними
    const bool top = parent && (parent->window()->windowFlags() & Qt::WindowStaysOnTopHint);
    setWindowFlags(Qt::Dialog | Qt::FramelessWindowHint | (top ? Qt::WindowStaysOnTopHint : Qt::WindowFlags()));
    updatePalette();
    setWindowTitle(title);
    setStyleSheet(css.isEmpty() ? SetUi::styleSheet() : css);
    setFont(SetUi::font(Font::Body));
    m_body = new QVBoxLayout(this);
    m_body->setContentsMargins(S24, S24 - S4, S24, S16);
    m_body->setSpacing(S8);
    auto* head = new QLabel(title);
    QFont f = SetUi::font(Font::GroupTitle);
    f.setPixelSize(16);
    head->setFont(f);
    m_body->addWidget(head);
}

void Window::paintEvent(QPaintEvent*)
{
    const SetUi::Palette& p = SetUi::pal();
    QPainter g(this);
    g.fillRect(rect(), p.card);
    g.setPen(p.cardBorder);
    g.drawRect(rect().adjusted(0, 0, -1, -1));
}

void Window::showEvent(QShowEvent* e)
{
    QDialog::showEvent(e);
    if (!testAttribute(Qt::WA_DontShowOnScreen))
        WinShell::setCornerRadius(this, 8);
}

void Window::mousePressEvent(QMouseEvent* e)
{
    if (e->button() == Qt::LeftButton && windowHandle())
        windowHandle()->startSystemMove(); // заголовка нет — тянется за пустое место
}

std::unique_ptr<QDialog> make(QWidget* parent, const QString& title, const QString& text, const QString& action, Kind kind, const QString* value)
{
    using namespace SetUi;
    auto dlg = std::make_unique<Window>(parent, title);
    QVBoxLayout* v = dlg->body();
    v->setSizeConstraint(QLayout::SetFixedSize);
    auto* body = new QLabel(text);
    body->setObjectName(QStringLiteral("sub"));
    body->setFont(SetUi::font(Font::Body));
    body->setTextFormat(Qt::PlainText); // в тексте бывают названия плиток и файлов
    body->setWordWrap(true);
    body->setFixedWidth(380);
    v->addWidget(body);

    QLineEdit* edit = nullptr;
    if (value)
    {
        edit = new QLineEdit(*value);
        edit->setObjectName(QStringLiteral("askValue"));
        edit->setMinimumHeight(34);
        edit->setAccessibleName(text);
        edit->selectAll();
        v->addWidget(edit);
    }

    auto* h = new QHBoxLayout;
    h->setContentsMargins(0, S12, 0, 0);
    h->setSpacing(S8);
    h->addStretch(1);
    const bool danger = kind == Kind::Danger;
    QPushButton* ok = actionButton(action.isEmpty() ? TXT("Понятно") : action, !danger);
    if (danger) // потеря видна до щелчка: цветной только текст, рамка — это фокус
        ok->setStyleSheet(QStringLiteral("QPushButton { color: %1; }").arg(Theme::Signal.color().name()));
    h->addWidget(ok);
    QObject::connect(ok, &QPushButton::clicked, dlg.get(), &QDialog::accept);
    QPushButton* cancel = nullptr;
    if (!action.isEmpty())
    {
        cancel = actionButton(TXT("Отмена"));
        h->addWidget(cancel);
        QObject::connect(cancel, &QPushButton::clicked, dlg.get(), &QDialog::reject);
    }
    v->addLayout(h);
    QPushButton* def = danger && cancel ? cancel : ok;
    def->setDefault(true);
    if (edit)
    {
        const auto sync = [ok](const QString& s) { ok->setEnabled(!s.trimmed().isEmpty()); };
        sync(*value);
        QObject::connect(edit, &QLineEdit::textChanged, ok, sync);
        edit->setFocus();
    }
    else
        def->setFocus();
    return dlg;
}

std::unique_ptr<QDialog> makeSite(QWidget* parent, const QString& title, const QString& url, const QString& name, const Suggest& suggest)
{
    using namespace SetUi;
    auto dlg = std::make_unique<Window>(parent, title);
    QVBoxLayout* v = dlg->body();
    v->setSizeConstraint(QLayout::SetFixedSize);
    const auto field = [v](const QString& label, const QString& value, const char* object) {
        auto* head = new QLabel(label);
        head->setObjectName(QStringLiteral("sub"));
        head->setFont(SetUi::font(Font::Body));
        head->setFixedWidth(380);
        v->addWidget(head);
        auto* edit = new QLineEdit(value);
        edit->setObjectName(QLatin1String(object));
        edit->setMinimumHeight(34);
        edit->setAccessibleName(label);
        v->addWidget(edit);
        return edit;
    };
    QLineEdit* address = field(TXT("Адрес (например, youtube.com):"), url, "askValue");
    const QString first = url.trimmed().isEmpty() ? QString() : suggest(url);
    QLineEdit* title2 = field(TXT("Название:"), name.isEmpty() ? first : name, "askName");

    auto* h = new QHBoxLayout;
    h->setContentsMargins(0, S12, 0, 0);
    h->setSpacing(S8);
    h->addStretch(1);
    QPushButton* ok = actionButton(TXT("Сохранить"), true);
    QPushButton* cancel = actionButton(TXT("Отмена"));
    h->addWidget(ok);
    h->addWidget(cancel);
    v->addLayout(h);
    QObject::connect(ok, &QPushButton::clicked, dlg.get(), &QDialog::accept);
    QObject::connect(cancel, &QPushButton::clicked, dlg.get(), &QDialog::reject);
    ok->setDefault(true);

    // Своё название не трогаем; подставленное из адреса — меняется вместе с ним
    auto own = std::make_shared<bool>(!name.isEmpty() && name != first);
    QObject::connect(title2, &QLineEdit::textEdited, dlg.get(), [own](const QString& s) { *own = !s.trimmed().isEmpty(); });
    const auto sync = [ok, title2, own, suggest](const QString& s) {
        ok->setEnabled(Config::looksLikeAddress(s));
        if (!*own)
            title2->setText(s.trimmed().isEmpty() ? QString() : suggest(s));
    };
    ok->setEnabled(Config::looksLikeAddress(url));
    QObject::connect(address, &QLineEdit::textChanged, dlg.get(), sync);
    address->selectAll();
    address->setFocus();
    return dlg;
}

bool site(QWidget* parent, const QString& title, QString& url, QString& name, const Suggest& suggest)
{
    const auto dlg = makeSite(parent, title, url, name, suggest);
    if (dlg->exec() != QDialog::Accepted)
        return false;
    url = dlg->findChild<QLineEdit*>(QStringLiteral("askValue"))->text().trimmed();
    name = dlg->findChild<QLineEdit*>(QStringLiteral("askName"))->text().trimmed();
    return !url.isEmpty();
}

bool confirm(QWidget* parent, const QString& title, const QString& text, const QString& action, Kind kind)
{
    return make(parent, title, text, action, kind)->exec() == QDialog::Accepted;
}

void tell(QWidget* parent, const QString& title, const QString& text)
{
    make(parent, title, text, {}, Kind::Normal)->exec();
}

bool text(QWidget* parent, const QString& title, const QString& label, QString& value)
{
    const auto dlg = make(parent, title, label, TXT("Сохранить"), Kind::Normal, &value);
    if (dlg->exec() != QDialog::Accepted)
        return false;
    value = dlg->findChild<QLineEdit*>(QStringLiteral("askValue"))->text().trimmed();
    return !value.isEmpty();
}
}
