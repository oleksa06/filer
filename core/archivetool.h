// What libarchive cannot do is left to 7-Zip and RAR: passwords of 7z and RAR
// files, making those, and kinds that are rare.
#pragma once

#include "core/archive.h"

namespace core {

bool hasSevenZip();
bool hasRar();  // it is not free, so many do without

ArchiveList listWithTool(const QByteArray& path, const QByteArray& password, const std::function<bool()>& halted, int most);
Unpacked unpackWithTool(const QByteArray& path, int folder, const QByteArray& password, const ArchiveJob& job);

// Makes `name` in the folder, a .7z or a .rar. With a password names are hidden as well.
bool packWithTool(const QList<PackItem>& items, int folder, const QByteArray& name, const QByteArray& password, const ArchiveJob& job);

}  // namespace core
