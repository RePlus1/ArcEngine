#pragma once
#include "EditorLanguage.h"
#include <QApplication>
#include <QRegularExpression>
#include <QClipboard>
#include <QFileDialog>
#include <QFileInfo>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QVBoxLayout>
#include <filesystem>
#include <functional>

namespace Arc::Editor::Destinations
{
namespace fs = std::filesystem;
inline QString text(const fs::path &path)
{
    return QString::fromStdWString(path.generic_wstring());
}

// Compare components before and after resolving links. Never interpret an
// unsuccessful relative conversion as the root.
inline bool validate(const fs::path &root, const fs::path &path, bool existing)
{
    if (root.empty() || path.empty() || !root.is_absolute() || !path.is_absolute())
        return false;
    auto rel = path.lexically_relative(root);
    if (rel.empty() || rel.has_root_path())
        return false;
    std::error_code ec;
    auto real = fs::canonical(root, ec);
    if (ec || !fs::is_directory(real, ec))
        return false;
    fs::path cursor = root;
    for (auto &part : rel)
    {
        if (part == "." || part.empty())
            continue;
        if (part == ".." || part.native().find(L':') != std::wstring::npos)
            return false;
        cursor /= part;
        QFileInfo info(text(cursor));
        if (info.isSymLink() || info.isJunction() || (info.exists() && !info.isDir()))
            return false;
    }
    auto dest = fs::weakly_canonical(path, ec);
    if (ec || (existing && !fs::is_directory(dest, ec)))
        return false;
    auto sub = dest.lexically_relative(real);
    return !ec && !sub.empty() && !sub.has_root_path() && *sub.begin() != "..";
}
inline bool prepare(const fs::path &root, const fs::path &path)
{
    if (!validate(root, path, false))
        return false;
    std::error_code ec;
    fs::create_directories(path, ec);
    return !ec && validate(root, path, true);
}
inline QPushButton *button(const char *name)
{
    auto *b = new QPushButton(I18n::translate(name));
    b->setAutoDefault(false);
    b->setDefault(false);
    return b;
}
class PathEdit final : public QLineEdit
{
    QString full;

  public:
    explicit PathEdit(QWidget *parent) : QLineEdit(parent)
    {
        setMinimumWidth(0);
    }
    void display(QString value)
    {
        full = value;
        QSignalBlocker guard(this);
        setText(hasFocus() ? full : fontMetrics().elidedText(full, Qt::ElideMiddle, qMax(20, width() - 18)));
        setCursorPosition(0);
    }
    void resizeEvent(QResizeEvent *e) override
    {
        QLineEdit::resizeEvent(e);
        if (!hasFocus())
            display(full);
    }
    void focusInEvent(QFocusEvent *e) override
    {
        QLineEdit::focusInEvent(e);
        display(full);
        selectAll();
    }
    void focusOutEvent(QFocusEvent *e) override
    {
        QLineEdit::focusOutEvent(e);
        display(full);
    }
    void remember(QString value)
    {
        full = value;
    }
};
class Location final : public QWidget
{
    fs::path root_, target_;
    PathEdit *field;
    QLabel *preview{};
    QLineEdit *name{};
    QString ext;
    bool importing;
    QString label() const
    {
        const auto rel = target_.lexically_relative(root_);
        if (rel.empty() || *rel.begin() == "..")
            return text(target_);
        return text(root_.filename()) + "/" + (rel == "." ? QString{} : text(rel));
    }
    void updatePath()
    {
        field->setToolTip(text(target_));
        if (preview)
        {
            std::error_code ec;
            auto file = name->text().trimmed();
            if (!file.endsWith(ext, Qt::CaseInsensitive))
                file += ext;
            auto path = label();
            if (!path.endsWith('/'))
                path += "/";
            preview->setText(
                !valid()
                    ? I18n::translate("Invalid asset destination")
                    : path + file +
                          (fs::is_directory(target_, ec) ? QString{} : I18n::translate(" · Will create folder")));
            preview->setToolTip(text(target_ / file.toStdWString()));
        }
        if (changed)
            changed();
    }

  public:
    std::function<void()> changed;
    Location(fs::path root, fs::path target, bool isImport, QWidget *parent)
        : QWidget(parent), root_(std::move(root)), target_(std::move(target)), importing(isImport)
    {
        auto *box = new QVBoxLayout(this);
        box->setContentsMargins(0, 0, 0, 0);
        box->setSpacing(3);
        auto *row = new QHBoxLayout;
        box->addLayout(row);
        row->addWidget(new QLabel(importing ? I18n::translate("Import to") : I18n::translate("Save in")));
        field = new PathEdit(this);
        field->setObjectName(importing ? "AssetsImportDestination" : "AssetsCreateDestination");
        field->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
        row->addWidget(field, 1);
        auto *browse = button("Choose folder");
        browse->setObjectName(importing ? "AssetsImportBrowse" : "AssetsCreateBrowse");
        auto *home = button("Asset root");
        home->setObjectName(importing ? "AssetsImportRoot" : "AssetsCreateRoot");
        row->addWidget(browse);
        row->addWidget(home);
        if (importing)
        {
            auto *copy = button("Copy path");
            row->addWidget(copy);
            connect(copy, &QPushButton::clicked, this,
                    [this] { QApplication::clipboard()->setText(text(target_)); });
        }
        connect(browse, &QPushButton::clicked, this, [this] {
            const auto dir = QFileDialog::getExistingDirectory(
                this, I18n::translate("Choose folder"), text(validate(root_, target_, true) ? target_ : root_),
                QFileDialog::ShowDirsOnly | QFileDialog::DontResolveSymlinks);
            if (!dir.isEmpty())
                setPath(dir.toStdWString());
        });
        connect(home, &QPushButton::clicked, this, [this] { setPath(root_); });
        connect(field, &QLineEdit::textChanged, this, [this](QString t) {
            field->remember(t);
            t = QDir::fromNativeSeparators(t.trimmed());
            const QString prefix = text(root_.filename());
            if (t.isEmpty())
                target_.clear();
            else if (t == prefix || t == prefix + "/")
                target_ = root_;
            else
            {
                if (t.startsWith(prefix + "/", Qt::CaseInsensitive))
                    t.remove(0, prefix.size() + 1);
                auto path = fs::path(t.toStdWString());
                target_ = path.has_root_path() ? path : root_ / path;
            }
            updatePath();
        });
        field->display(label());
        updatePath();
    }
    void setPath(fs::path path)
    {
        target_ = std::move(path);
        field->display(label());
        updatePath();
    }
    bool valid() const
    {
        return validate(root_, target_, false);
    }
    const fs::path &path() const
    {
        return target_;
    }
    void bind(QLineEdit *edit, QString suffix)
    {
        name = edit;
        ext = suffix;
        preview = new QLabel(this);
        preview->setObjectName("AssetsCreatePreview");
        preview->setTextFormat(Qt::PlainText);
        preview->setWordWrap(true);
        preview->setMinimumWidth(0);
        preview->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
        layout()->addWidget(preview);
        connect(edit, &QLineEdit::textChanged, this, [this] { updatePath(); });
        updatePath();
    }
};

inline fs::path ask(QWidget *parent, const fs::path &root, fs::path initial, QString title, QString label,
                    QString suggested, QString extension, bool overwrite, std::function<bool()> valid)
{
    QDialog dialog(parent);
    dialog.setWindowTitle(title);
    dialog.resize(540, 160);
    auto *layout = new QVBoxLayout(&dialog);
    auto *name = new QLineEdit(suggested);
    name->setObjectName("AssetsCreateName");
    name->selectAll();
    layout->addWidget(new QLabel(label));
    layout->addWidget(name);
    auto *location = new Location(root, initial, false, &dialog);
    location->bind(name, extension);
    layout->addWidget(location);
    auto *error = new QLabel;
    error->setProperty("warningBanner", true);
    error->hide();
    layout->addWidget(error);
    auto *row = new QHBoxLayout;
    row->addStretch();
    layout->addLayout(row);
    auto *cancel = button("Cancel");
    auto *confirm = button(overwrite ? "Save" : "Create");
    confirm->setProperty("variant", "primary");
    confirm->setObjectName("AssetsCreateConfirm");
    row->addWidget(cancel);
    row->addWidget(confirm);
    fs::path result;
    QObject::connect(cancel, &QPushButton::clicked, &dialog, &QDialog::reject);
    QObject::connect(confirm, &QPushButton::clicked, &dialog, [&] {
        auto base = name->text().trimmed();
        if (base.endsWith(extension, Qt::CaseInsensitive))
            base.chop(extension.size());
        auto fail = [&](const char *message) {
            error->setText(I18n::translate(message));
            error->show();
        };
        if (base.isEmpty() || base == "." || base == ".." ||
            base.contains(QRegularExpression(QStringLiteral(R"rx([\\/:*?"<>|])rx"))))
            return fail("Invalid file name.");
        if (!valid() || !location->valid())
            return fail("Invalid asset destination");
        const fs::path path = location->path() / (base + extension).toStdWString();
        QFileInfo info(text(path));
        if (info.isSymLink() || info.isJunction() || info.isDir())
            return fail("Invalid asset destination");
        if (info.exists())
        {
            if (!overwrite)
                return fail("A file with that name already exists.");
            if (QMessageBox::question(&dialog, title, I18n::translate("Replace existing file?"),
                                      QMessageBox::Yes | QMessageBox::No, QMessageBox::No) != QMessageBox::Yes)
                return;
        }
        if (!valid() || !location->valid())
            return fail("Invalid asset destination");
        if (overwrite && !prepare(root, path.parent_path()))
            return fail("Invalid asset destination");
        result = path;
        dialog.accept();
    });
    return dialog.exec() == QDialog::Accepted && valid() ? result : fs::path{};
}
} // namespace Arc::Editor::Destinations
