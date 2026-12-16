#pragma once

#include <QStringList>

#include "lsp/LspTypes.h"

namespace CodeTooltip {

// Rich text for a tooltip: the problems first, then what the server knows about
// the symbol. Empty if there is nothing to show. Text from a server cannot bring
// HTML or load images, since it may quote any file of the project.
QString html(const QStringList &problems, const LspHover &hover, const QString &codeFont);

} // namespace CodeTooltip
