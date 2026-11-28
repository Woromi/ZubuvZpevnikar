#include "GitTrust.hpp"

#include "convert.hpp"

#include <QFileInfo>
#include <QSettings>
#include <QVariantMap>
#include <zub/core/gitrepo.hpp>

namespace gittrust {

namespace {

const auto trustedKey = QStringLiteral("git/trustedLibraries"); // folder -> its risks, joined

QString folderKey(const std::filesystem::path& root) {
    const QFileInfo info(toQString(root));
    const QString canonical = info.canonicalFilePath();
    return canonical.isEmpty() ? info.absoluteFilePath() : canonical;
}

QString signature(const std::vector<std::string>& risks) {
    QStringList names;
    for (const auto& risk : risks)
        names << toQString(risk);
    return names.join(QLatin1Char('\n'));
}

} // namespace

std::vector<std::string> risks(const std::filesystem::path& root) {
    return zub::git::repositoryRisks(root);
}

bool isTrusted(const std::filesystem::path& root) {
    const auto found = risks(root);
    if (found.empty())
        return true;
    const QVariantMap trusted = QSettings{}.value(trustedKey).toMap();
    const auto entry = trusted.constFind(folderKey(root));
    return entry != trusted.constEnd() && entry->toString() == signature(found);
}

void trust(const std::filesystem::path& root) {
    QSettings settings;
    QVariantMap trusted = settings.value(trustedKey).toMap();
    trusted.insert(folderKey(root), signature(risks(root)));
    settings.setValue(trustedKey, trusted);
}

} // namespace gittrust
