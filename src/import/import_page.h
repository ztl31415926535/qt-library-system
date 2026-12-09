#pragma once

#include <QWidget>

namespace Accounts
{
struct Session;
}

QWidget *createImportPage(const Accounts::Session &session);
