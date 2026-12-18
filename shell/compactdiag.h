// The latest compact-mode layout line from a page (class and id names only, never text), kept so Logs -> Copy can show it
// as its own section: the page may have sent it long before the log tail was copied.
#pragma once
#include <QString>

namespace fugue::shell::compactdiag {

// Replaces the kept line, with CR/LF removed and at most 300 characters.
void set(const QString& text);
// "===== compact diag ... =====" and the line, or empty when nothing was recorded.
QString section();

}  // namespace fugue::shell::compactdiag
