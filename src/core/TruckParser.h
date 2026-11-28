#pragma once

#include "TruckDocument.h"

namespace nbeditor {

class TruckParser {
public:
    static TruckDocument parse(const QString &text, const QString &sourcePath = {});
};

} // namespace nbeditor
