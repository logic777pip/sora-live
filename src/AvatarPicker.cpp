#include "AvatarPicker.h"

#include "Theme.h"

#include <QDir>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QLabel>
#include <QListWidget>
#include <QProcess>
#include <QPushButton>
#include <QVBoxLayout>

AvatarPicker::AvatarPicker(const QString& dir, const QString& current, QWidget* parent) : QDialog(parent)
{
    setWindowTitle(QStringLiteral("选择形象"));
    setStyleSheet(Theme::dialogStyle());
    resize(680, 480);

    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(16, 16, 16, 14);
    root->setSpacing(10);

    auto* title = new QLabel(QStringLiteral("形象资源"));
    title->setFont(Theme::uiFont(16, true));
    root->addWidget(title);

    auto* hint = new QLabel(QStringLiteral("静态立绘（png/jpg）与 Live2D 模型（含 model3.json 的目录，"
                                           "Cubism 2.1 的 .moc）都可以直接用。"));
    hint->setObjectName(QStringLiteral("hint"));
    hint->setWordWrap(true);
    root->addWidget(hint);

    m_list = new QListWidget();
    m_list->setViewMode(QListView::IconMode);
    m_list->setIconSize(QSize(112, 112));
    m_list->setGridSize(QSize(150, 168));
    m_list->setResizeMode(QListView::Adjust);
    m_list->setMovement(QListView::Static);
    m_list->setSpacing(6);
    m_list->setStyleSheet(QStringLiteral(
        "QListWidget { background: #1a1b22; border: 1px solid rgba(255,255,255,18); border-radius: 10px; }"
        "QListWidget::item { color: #c9ccd6; border-radius: 8px; padding: 6px; }"
        "QListWidget::item:selected { background: rgba(232,158,176,45); color: #ffffff; }"));

    QDir d(dir);
    const QStringList filters = {"*.png", "*.jpg", "*.jpeg", "*.webp", "*.bmp"};
    for (const QFileInfo& fi : d.entryInfoList(filters, QDir::Files, QDir::Name)) {
        auto* item = new QListWidgetItem(QIcon(fi.absoluteFilePath()), fi.fileName());
        item->setData(Qt::UserRole, fi.absoluteFilePath());
        item->setToolTip(fi.absoluteFilePath());
        m_list->addItem(item);
        if (QFileInfo(current).absoluteFilePath() == fi.absoluteFilePath())
            m_list->setCurrentItem(item);
    }
    // Live2D 模型：以目录为一项（目录里含 model3.json / model.json），图标借用首张纹理
    for (const QFileInfo& di : d.entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name)) {
        const QDir sub(di.absoluteFilePath());
        const QStringList cfgs = sub.entryList({"*.model3.json", "*.model.json"}, QDir::Files);
        if (cfgs.isEmpty())
            continue;
        const QStringList texs = sub.entryList({"*.png"}, QDir::Files, QDir::Name);
        QIcon icon;
        if (!texs.isEmpty())
            icon = QIcon(sub.filePath(texs.first()));
        auto* item = new QListWidgetItem(icon, di.fileName() + QStringLiteral("\n(Live2D)"));
        item->setData(Qt::UserRole, di.absoluteFilePath());
        item->setToolTip(cfgs.first());
        m_list->addItem(item);
        if (QFileInfo(current).absoluteFilePath() == di.absoluteFilePath()
            || QFileInfo(current).absolutePath() == di.absoluteFilePath())
            m_list->setCurrentItem(item);
    }
    for (const QFileInfo& fi : d.entryInfoList({"*.model3.json", "*.model.json"}, QDir::Files,
                                               QDir::Name)) {
        auto* item = new QListWidgetItem(QStringLiteral("Live2D\n") + fi.fileName());
        item->setData(Qt::UserRole, fi.absoluteFilePath());
        item->setToolTip(fi.absoluteFilePath());
        m_list->addItem(item);
        if (QFileInfo(current).absoluteFilePath() == fi.absoluteFilePath())
            m_list->setCurrentItem(item);
    }

    root->addWidget(m_list, 1);

    auto* row = new QHBoxLayout();
    auto* openDir = new QPushButton(QStringLiteral("打开资源目录"));
    auto* cancel = new QPushButton(QStringLiteral("取消"));
    auto* ok = new QPushButton(QStringLiteral("使用此形象"));
    ok->setObjectName(QStringLiteral("primary"));
    row->addWidget(openDir);
    row->addStretch(1);
    row->addWidget(cancel);
    row->addWidget(ok);
    root->addLayout(row);

    connect(openDir, &QPushButton::clicked, this, [dir]() {
        QProcess::startDetached(QStringLiteral("explorer.exe"), {QDir::toNativeSeparators(dir)});
    });
    connect(cancel, &QPushButton::clicked, this, &QDialog::reject);
    connect(ok, &QPushButton::clicked, this, &QDialog::accept);
    connect(m_list, &QListWidget::itemDoubleClicked, this, [this](QListWidgetItem* it) {
        const QString p = it->data(Qt::UserRole).toString();
        if (!p.isEmpty()) {
            m_selected = p;
            accept();
        }
    });
    connect(m_list, &QListWidget::itemSelectionChanged, this, [this]() {
        if (auto* it = m_list->currentItem())
            m_selected = it->data(Qt::UserRole).toString();
    });
    if (auto* it = m_list->currentItem())
        m_selected = it->data(Qt::UserRole).toString();
}
