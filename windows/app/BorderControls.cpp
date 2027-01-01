#include "BorderControls.h"

#include "AppSettings.h"
#include "Theme.h"
#include "Vocabulary.h"
#include "Widgets.h"

#include <QAbstractButton>
#include <QColorDialog>
#include <QDoubleValidator>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QLocale>
#include <QPainter>
#include <QSettings>
#include <QSignalBlocker>
#include <QVBoxLayout>

#include <algorithm>

namespace {

// The last colour of one's own, for every picture ("0.85 0.81 0.75"), as the
// Mac keeps it.
const QString kColourKey = QStringLiteral("borderColour");

QColor onScreen(const PrintBorder::Colour &c)
{
    const auto held = [](double v) { return int(std::clamp(v, 0.0, 1.0) * 255 + 0.5); };
    return QColor(held(c.red), held(c.green), held(c.blue));
}

} // namespace

// A colour to choose, with a ring round the one chosen: a disc for white and
// black, a pill for one's own.
class BorderControls::Swatch : public QAbstractButton
{
public:
    Swatch(const QString &name, bool pill)
    {
        setCheckable(true);
        setAccessibleName(name);
        setToolTip(name);
        setCursor(Qt::PointingHandCursor);
        setFocusPolicy(Qt::TabFocus);
        setFixedSize(theme::px(pill ? 42 : 22), theme::px(22));
    }
    void setColour(const QColor &colour)
    {
        m_colour = colour;
        update();
    }

protected:
    // the border says which is chosen, not the click
    void nextCheckState() override {}
    void paintEvent(QPaintEvent *) override
    {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        const double gap = theme::px(3);
        const QRectF whole = QRectF(rect()).adjusted(0.75, 0.75, -0.75, -0.75);
        const QRectF inner = whole.adjusted(gap, gap, -gap, -gap);
        p.setPen(QPen(QColor(128, 128, 128, 180), 1));
        p.setBrush(m_colour);
        p.drawRoundedRect(inner, inner.height() / 2, inner.height() / 2);
        if (isChecked() || hasFocus()) {
            p.setPen(QPen(isChecked() ? theme::accent() : theme::tertiary(), 1.5));
            p.setBrush(Qt::NoBrush);
            p.drawRoundedRect(whole, whole.height() / 2, whole.height() / 2);
        }
    }

private:
    QColor m_colour = Qt::white;
};

BorderControls::BorderControls(QWidget *parent)
    : QWidget(parent)
{
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(theme::px(5));
    m_enabled = new ToggleRow(QStringLiteral("Add a border"));
    m_enabled->setHelp(QStringLiteral("A border round the picture, on screen and in the files Export writes. It is outside "
                                      "the picture: the film, the meters and the histogram do not see it."));
    connect(m_enabled, &ToggleRow::toggled, this, [this](bool on) {
        PrintBorder b = m_border;
        b.enabled = on;
        change(b);
    });
    layout->addWidget(m_enabled);

    m_controls = new QWidget;
    auto *controls = new QVBoxLayout(m_controls);
    controls->setContentsMargins(0, 0, 0, 0);
    controls->setSpacing(theme::px(5));
    m_canvas = new Choice(QStringLiteral("Canvas"));
    for (size_t i = 0; i < borderCanvases().size(); ++i)
        m_canvas->addItem(borderCanvases()[i].name, int(i));
    m_canvas->setHelp(QStringLiteral(
        "The proportions of the picture with its border, width to height. Even all round is as wide on every side; any "
        "other is wider on two of them, so the whole picture fits, uncut."));
    connect(m_canvas, &Choice::chosen, this, [this](const QVariant &v) {
        const BorderCanvas &choice = borderCanvases()[size_t(v.toInt())];
        m_typing = choice.custom;
        PrintBorder b = m_border;
        b.canvas = choice.custom ? std::optional(b.canvas.value_or(PrintBorder::Proportion{})) : choice.proportion;
        change(b);
        refresh();
    });
    controls->addWidget(m_canvas);

    m_custom = new QWidget;
    auto *sides = new QHBoxLayout(m_custom);
    sides->setContentsMargins(0, 1, 0, 1);
    sides->setSpacing(theme::px(4));
    const auto side = [](const QString &name) {
        auto *field = new QLineEdit;
        field->setFixedWidth(theme::px(56));
        field->setFont(theme::panelLabel());
        field->setAccessibleName(name);
        auto *validator = new QDoubleValidator(0.01, 100000, 3, field);
        validator->setNotation(QDoubleValidator::StandardNotation);
        field->setValidator(validator);
        return field;
    };
    m_canvasWidth = side(QStringLiteral("Canvas width"));
    m_canvasHeight = side(QStringLiteral("Canvas height"));
    auto *colon = new QLabel(QStringLiteral(":"));
    colon->setFont(theme::panelLabel());
    sides->addWidget(m_canvasWidth);
    sides->addWidget(colon);
    sides->addWidget(m_canvasHeight);
    sides->addStretch(1);
    const auto typed = [this] {
        // a field left as it was says nothing new, as when it goes with
        // another canvas chosen
        const PrintBorder::Proportion was = m_border.canvas.value_or(PrintBorder::Proportion{});
        const QLocale locale;
        if (m_canvasWidth->text() == locale.toString(was.width, 'g', 6)
            && m_canvasHeight->text() == locale.toString(was.height, 'g', 6))
            return;
        const double w = locale.toDouble(m_canvasWidth->text()), h = locale.toDouble(m_canvasHeight->text());
        if (!(w > 0 && h > 0))
            return;
        m_typing = true;
        PrintBorder b = m_border;
        b.canvas = PrintBorder::Proportion{w, h};
        change(b);
    };
    connect(m_canvasWidth, &QLineEdit::editingFinished, this, typed);
    connect(m_canvasHeight, &QLineEdit::editingFinished, this, typed);
    controls->addWidget(m_custom);

    auto *colours = new QWidget;
    auto *row = new QHBoxLayout(colours);
    row->setContentsMargins(0, 0, 0, 0);
    row->setSpacing(theme::px(4));
    auto *title = new QLabel(QStringLiteral("Colour"));
    title->setFont(theme::panelLabel());
    m_white = new Swatch(QStringLiteral("White"), false);
    m_white->setColour(Qt::white);
    m_black = new Swatch(QStringLiteral("Black"), false);
    m_black->setColour(Qt::black);
    m_own = new Swatch(QStringLiteral("Own colour"), true);
    m_own->setToolTip(QStringLiteral("A colour of your own. Pick Screen Color, in the window it opens, takes one from the "
                                     "picture."));
    row->addWidget(title);
    row->addSpacing(theme::px(2));
    row->addWidget(m_white);
    row->addWidget(m_black);
    row->addWidget(m_own);
    row->addStretch(1);
    const auto choose = [this](PrintBorder::Colour colour) {
        closePanel();
        PrintBorder b = m_border;
        b.colour = colour;
        change(b);
        refresh();
    };
    connect(m_white, &QAbstractButton::clicked, this, [choose] { choose(PrintBorder::Colour::white()); });
    connect(m_black, &QAbstractButton::clicked, this, [choose] { choose(PrintBorder::Colour::black()); });
    connect(m_own, &QAbstractButton::clicked, this, [this] { pick(); });
    controls->addWidget(colours);

    m_width = new ParamSlider(QStringLiteral("Width"), PrintBorder::kNarrowest * 100, PrintBorder::kWidest * 100,
                              PrintBorder::kStandardWidth * 100, 1, QStringLiteral(" %"));
    m_width->setFinerLow();
    m_width->setHelp(QStringLiteral(
        "How wide the border is where it is narrowest, as a share of the picture's short edge. At 0 % a canvas of "
        "another shape than the picture adds only the two bars it needs."));
    connect(m_width, &ParamSlider::valueChanged, this, [this](double v) {
        PrintBorder b = m_border;
        b.width = v / 100;
        change(b);
    });
    controls->addWidget(m_width);
    layout->addWidget(m_controls);
    refresh();
}

BorderControls::~BorderControls()
{
    delete m_panel;
}

void BorderControls::setBorder(const PrintBorder &border, const QString &picture)
{
    if (picture != m_picture)
        m_typing = false;
    m_picture = picture;
    m_border = border;
    // nothing left to colour
    if (!m_border.enabled)
        closePanel();
    refresh();
}

QColorDialog *BorderControls::colourPanel() const
{
    return m_panel && m_panel->isVisible() ? m_panel.data() : nullptr;
}

void BorderControls::change(const PrintBorder &border)
{
    if (border == m_border)
        return;
    m_border = border;
    emit borderChanged(border);
}

void BorderControls::refresh()
{
    m_enabled->setChecked(m_border.enabled);
    m_controls->setVisible(m_border.enabled);
    const int choice = borderCanvas(m_border, m_typing);
    m_canvas->setCurrent(choice);
    m_custom->setVisible(borderCanvases()[size_t(choice)].custom);
    const PrintBorder::Proportion sides = m_border.canvas.value_or(PrintBorder::Proportion{});
    if (!m_canvasWidth->hasFocus())
        m_canvasWidth->setText(QLocale().toString(sides.width, 'g', 6));
    if (!m_canvasHeight->hasFocus())
        m_canvasHeight->setText(QLocale().toString(sides.height, 'g', 6));
    m_white->setChecked(m_border.colour == PrintBorder::Colour::white());
    m_black->setChecked(m_border.colour == PrintBorder::Colour::black());
    m_own->setChecked(isOwn());
    const QColor shown = onScreen(own());
    m_own->setColour(shown);
    // undone, or another picture's: the panel goes along
    if (QColorDialog *panel = colourPanel(); panel && panel->currentColor().rgb() != shown.rgb()) {
        const QSignalBlocker quiet(panel);
        panel->setCurrentColor(shown);
    }
    m_width->setValue(m_border.width * 100);
}

bool BorderControls::isOwn() const
{
    return m_border.colour != PrintBorder::Colour::white() && m_border.colour != PrintBorder::Colour::black();
}

PrintBorder::Colour BorderControls::own() const
{
    if (isOwn())
        return m_border.colour;
    const QStringList kept = appSettings().value(kColourKey).toString().split(QLatin1Char(' '), Qt::SkipEmptyParts);
    double v[3] = {};
    bool good = kept.size() == 3;
    for (int i = 0; good && i < 3; ++i)
        v[i] = kept[i].toDouble(&good);
    return good ? PrintBorder::Colour{v[0], v[1], v[2]} : PrintBorder::Colour::standard();
}

// Qt's own colour window, on every system: it has no OK to forget, what is
// picked shows at once, and Ctrl+Z takes it back.
void BorderControls::pick()
{
    const auto take = [this](const PrintBorder::Colour &colour) {
        const auto number = [](double v) { return QString::number(v, 'g', QLocale::FloatingPointShortest); };
        appSettings().setValue(kColourKey, QStringList{number(colour.red), number(colour.green), number(colour.blue)}
                                               .join(QLatin1Char(' ')));
        PrintBorder b = m_border;
        b.colour = colour;
        change(b);
        refresh();
    };
    if (!m_panel) {
        m_panel = new QColorDialog(window());
        m_panel->setOptions(QColorDialog::NoButtons | QColorDialog::DontUseNativeDialog);
        m_panel->setWindowTitle(QStringLiteral("Border Colour"));
        connect(m_panel, &QColorDialog::currentColorChanged, this, [take](const QColor &c) {
            take({c.red() / 255.0, c.green() / 255.0, c.blue() / 255.0});
        });
    }
    const PrintBorder::Colour colour = own();
    {
        const QSignalBlocker quiet(m_panel);
        m_panel->setCurrentColor(onScreen(colour));
    }
    take(colour);
    m_panel->show();
    m_panel->raise();
    m_panel->activateWindow();
}

void BorderControls::closePanel()
{
    if (m_panel)
        m_panel->hide();
}
