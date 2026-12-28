/*
Mod Organizer BSA handling

Copyright (C) 2012 Sebastian Herbord. All rights reserved.

This library is free software; you can redistribute it and/or
modify it under the terms of the GNU Lesser General Public
License as published by the Free Software Foundation; either
version 3 of the License, or (at your option) any later version.

This library is distributed in the hope that it will be useful,
but WITHOUT ANY WARRANTY; without even the implied warranty of
MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
Lesser General Public License for more details.

You should have received a copy of the GNU Lesser General Public
License along with this library; if not, write to the Free Software
Foundation, Inc., 51 Franklin Street, Fifth Floor, Boston, MA  02110-1301  USA
*/

#include <algorithm>
#include <filesystem>
#include <limits.h>

#include "bsaarchive.h"
#include "bsaexception.h"
#include "bsafile.h"
#include "bsafolder.h"

using std::fstream;

namespace BSA
{

static std::filesystem::path archivePath(const std::string& value)
{
  std::string normalized = value;
  std::replace(normalized.begin(), normalized.end(), '\\', '/');
  return std::filesystem::path(normalized);
}

Folder::Folder() : m_Parent(nullptr), m_Name()
{
  m_NameHash  = calculateBSAHash(m_Name);
  m_FileCount = 0;
  m_Offset    = UINT64_MAX;
}

Folder::Ptr Folder::readFolder(std::fstream& file, BSAUInt fileNamesLength,
                               BSAUInt& endPos)
{
  Folder::Ptr result(new Folder());
  result->m_NameHash  = readType<BSAHash>(file);
  result->m_FileCount = readType<BSAUInt>(file);
  result->m_Offset    = readType<BSAUInt>(file);
  std::streamoff pos  = file.tellg();

  file.seekg(result->m_Offset - fileNamesLength, fstream::beg);

  result->m_Name = readBString(file);

  for (BSAUInt i = 0; i < result->m_FileCount; ++i) {
    result->m_Files.push_back(File::Ptr(new File(file, result.get())));
  }

  if (static_cast<BSAUInt>(file.tellg()) > endPos) {
    endPos = static_cast<BSAUInt>(file.tellg());
  }

  file.seekg(pos);

  return result;
}

Folder::Ptr Folder::readFolderSE(std::fstream& file, BSAUInt fileNamesLength,
                                 BSAUInt& endPos)
{
  Folder::Ptr result(new Folder());
  result->m_NameHash  = readType<BSAHash>(file);
  result->m_FileCount = readType<BSAUInt>(file);
  readType<BSAUInt>(file);
  result->m_Offset   = readType<BSAHash>(file);
  std::streamoff pos = file.tellg();

  file.seekg(result->m_Offset - fileNamesLength, fstream::beg);

  result->m_Name = readBString(file);

  for (BSAUInt i = 0; i < result->m_FileCount; ++i) {
    result->m_Files.push_back(File::Ptr(new File(file, result.get())));
  }

  if (static_cast<BSAUInt>(file.tellg()) > endPos) {
    endPos = static_cast<BSAUInt>(file.tellg());
  }

  file.seekg(pos);

  return result;
}

void Folder::writeHeader(std::fstream& file) const
{
  writeType<BSAHash>(file, m_NameHash);
  writeType<BSAULong>(file, static_cast<BSAULong>(m_Files.size()));
  writeType<BSAULong>(file, m_OffsetWrite);
}

void Folder::writeData(std::fstream& file, BSAULong fileNamesLength) const
{
  m_OffsetWrite = static_cast<BSAULong>(file.tellp()) + fileNamesLength;
  writeBString(file, getFullPath());
  for (std::vector<File::Ptr>::const_iterator iter = m_Files.begin();
       iter != m_Files.end(); ++iter) {
    (*iter)->writeHeader(file);
  }
}

EErrorCode Folder::writeFileData(std::fstream& sourceFile,
                                 std::fstream& targetFile) const
{
  for (std::vector<File::Ptr>::const_iterator iter = m_Files.begin();
       iter != m_Files.end(); ++iter) {
    EErrorCode error = (*iter)->writeData(sourceFile, targetFile);
    if (error != ERROR_NONE) {
      return error;
    }
  }
  return ERROR_NONE;
}

std::string Folder::getFullPath() const
{
  if (m_Parent != nullptr) {
    std::string temp = m_Parent->getFullPath();
    if (temp.length() != 0) {
      return temp.append("\\").append(m_Name);
    } else {
      return m_Name;
    }
  } else {
    // root folder shouldn't have a name
    return std::string();
  }
}

void Folder::replacePlaceholder(const std::string& name, Folder::Ptr folder)
{
  folder->m_Name   = name;
  folder->m_Parent = this;

  Folder::Ptr existing = m_SubFoldersByName.at(name);
  if (!existing->m_Files.empty()) {
    // A second record for the same folder. Keep both, so each one still reads
    // its own file names.
    m_SubFolders.push_back(folder);
    return;
  }

  folder->m_SubFolders       = std::move(existing->m_SubFolders);
  folder->m_SubFoldersByName = std::move(existing->m_SubFoldersByName);
  for (const Folder::Ptr& child : folder->m_SubFolders) {
    child->m_Parent = folder.get();
  }

  std::replace(m_SubFolders.begin(), m_SubFolders.end(), existing, folder);
  m_SubFoldersByName[name] = folder;
}

void Folder::addFolderInt(Folder::Ptr folder)
{
  std::filesystem::path path = archivePath(folder->m_Name);
  if (path.empty()) {
    folder->m_Parent = this;
    if (m_SubFoldersByName.contains("")) {
      m_SubFoldersByName.at("")->m_Files.insert(m_SubFoldersByName.at("")->m_Files.end(),
                                                folder->m_Files.begin(),
                                                folder->m_Files.end());
      return;
    }
    m_SubFolders.push_back(folder);
    m_SubFoldersByName[""] = folder;
    return;
  }

  auto it              = path.begin();
  std::string firstStr = it->string();
  std::filesystem::path remaining;
  for (++it; it != path.end(); ++it) {
    remaining /= *it;
  }

  if (m_SubFoldersByName.contains(firstStr)) {
    if (remaining.empty()) {
      // Folder records are stored in hash order, so a subfolder may already have
      // created a placeholder for this one.
      replacePlaceholder(firstStr, folder);
      return;
    }
    // remove the matched part of the path and recurse
    folder->m_Name = remaining.string();
    m_SubFoldersByName.at(firstStr)->addFolderInt(folder);
    return;
  }

  // no subfolder matches, create one
  if (remaining.empty()) {
    // no more path components, add the new folder right here
    folder->m_Parent = this;
    m_SubFolders.push_back(folder);
    m_SubFoldersByName[firstStr] = folder;
  } else {
    // add dummy folder for the next path component
    Folder::Ptr dummy(new Folder);
    dummy->m_Parent = this;
    dummy->m_Name   = firstStr;
    folder->m_Name  = remaining.string();
    dummy->addFolderInt(folder);
    m_SubFolders.push_back(dummy);
    m_SubFoldersByName[firstStr] = dummy;
  }
}

Folder::Ptr Folder::addOrFindFolderInt(Folder* folder)
{
  std::filesystem::path path = archivePath(folder->m_Name);
  if (path.empty()) {
    if (m_SubFoldersByName.contains("")) {
      return m_SubFoldersByName.at("");
    }
    folder->m_Parent = this;
    m_SubFolders.push_back(Folder::Ptr(folder));
    m_SubFoldersByName[""] = m_SubFolders.back();
    return m_SubFolders.back();
  }

  auto it              = path.begin();
  std::string firstStr = it->string();
  std::filesystem::path remaining;
  for (++it; it != path.end(); ++it) {
    remaining /= *it;
  }

  if (m_SubFoldersByName.contains(firstStr)) {
    if (!remaining.empty()) {
      // remove the matched part of the path and recurse
      folder->m_Name = remaining.string();
      return m_SubFoldersByName.at(firstStr)->addOrFindFolderInt(folder);
    } else {
      return m_SubFoldersByName.at(firstStr);
    }
  }

  // no subfolder matches, create one
  if (remaining.empty()) {
    // no more path components, add the new folder right here
    folder->m_Parent = this;
    m_SubFolders.push_back(Folder::Ptr(folder));
    m_SubFoldersByName[firstStr] = m_SubFolders.back();
    return m_SubFolders.back();
  } else {
    // add dummy folder for the next path component
    Folder::Ptr dummy(new Folder);
    dummy->m_Parent    = this;
    dummy->m_Name      = firstStr;
    folder->m_Name     = remaining.string();
    Folder::Ptr result = dummy->addOrFindFolderInt(folder);
    m_SubFolders.push_back(dummy);
    m_SubFoldersByName[firstStr] = dummy;
    return result;
  }
}

Folder::Ptr Folder::addFolder(std::fstream& file, BSAUInt fileNamesLength,
                              BSAUInt& endPos, ArchiveType type)
{
  Folder::Ptr temp;
  if (type == ArchiveType::TYPE_SKYRIMSE)
    temp = readFolderSE(file, fileNamesLength, endPos);
  else
    temp = readFolder(file, fileNamesLength, endPos);
  addFolderInt(temp);

  return temp;
}

Folder::Ptr Folder::addFolderFromFile(std::string filePath, BSAUInt size,
                                      BSAHash offset, BSAUInt uncompressedSize,
                                      FO4TextureHeader header,
                                      std::vector<FO4TextureChunk>& texChunks)
{
  std::replace(filePath.begin(), filePath.end(), '\\', '/');
  const auto separator = filePath.rfind('/');
  const std::string folderPath =
      separator == std::string::npos ? std::string() : filePath.substr(0, separator);

  if (m_LastFolder == nullptr || m_LastFolderPath != folderPath) {
    const std::filesystem::path file(filePath);
    Folder* tempFolder = new Folder();

    tempFolder->m_NameHash = calculateBSAHash(filePath);
    tempFolder->m_Name     = file.parent_path().string();
    Folder::Ptr found      = addOrFindFolderInt(tempFolder);

    if (found.get() != tempFolder) {
      delete tempFolder;
    }

    m_LastFolderPath = folderPath;
    m_LastFolder     = found;
  }

  const Folder::Ptr result = m_LastFolder;
  const std::string fileName =
      separator == std::string::npos ? filePath : filePath.substr(separator + 1);

  result->m_FileCount++;
  result->m_Files.push_back(File::Ptr(new File(fileName, result.get(), size, offset,
                                               uncompressedSize, header, texChunks)));

  return result;
}

bool Folder::resolveFileNames(std::fstream& file, bool testHashes)
{
  bool hashesValid = true;
  for (std::vector<File::Ptr>::iterator iter = m_Files.begin(); iter != m_Files.end();
       ++iter) {
    try {
      (*iter)->readFileName(file, testHashes);
    } catch (const std::exception&) {
      hashesValid = false;
    }
  }
  return hashesValid;
}

const Folder::Ptr Folder::getSubFolder(unsigned int index) const
{
  return m_SubFolders.at(index);
}

unsigned int Folder::countFiles() const
{
  unsigned int result = 0;
  for (std::vector<Folder::Ptr>::const_iterator iter = m_SubFolders.begin();
       iter != m_SubFolders.end(); ++iter) {
    result += (*iter)->countFiles();
  }
  return result + static_cast<unsigned int>(m_Files.size());
}

const File::Ptr Folder::getFile(unsigned int index) const
{
  return m_Files.at(index);
}

Folder::Ptr Folder::addFolder(const std::string& folderName)
{
  Folder::Ptr newFolder(new Folder);
  newFolder->m_Name   = folderName;
  newFolder->m_Parent = this;
  m_SubFolders.push_back(newFolder);
  return newFolder;
}

void Folder::collectFolders(std::vector<Folder::Ptr>& folderList) const
{
  for (std::vector<Folder::Ptr>::const_iterator iter = m_SubFolders.begin();
       iter != m_SubFolders.end(); ++iter) {
    if ((*iter)->m_Files.size() != 0) {
      folderList.push_back(*iter);
    }
    (*iter)->collectFolders(folderList);
  }
}

void Folder::collectFiles(std::vector<File::Ptr>& fileList) const
{
  for (std::vector<File::Ptr>::const_iterator fileIter = m_Files.begin();
       fileIter != m_Files.end(); ++fileIter) {
    fileList.push_back(*fileIter);
  }
  for (std::vector<Folder::Ptr>::const_iterator folderIter = m_SubFolders.begin();
       folderIter != m_SubFolders.end(); ++folderIter) {
    (*folderIter)->collectFiles(fileList);
  }
}

void Folder::collectFileNames(std::vector<std::string>& nameList) const
{
  for (std::vector<File::Ptr>::const_iterator iter = m_Files.begin();
       iter != m_Files.end(); ++iter) {
    nameList.push_back((*iter)->getName());
  }
  for (std::vector<Folder::Ptr>::const_iterator iter = m_SubFolders.begin();
       iter != m_SubFolders.end(); ++iter) {
    (*iter)->collectFileNames(nameList);
  }
}

void Folder::collectFolderNames(std::vector<std::string>& nameList) const
{
  if (m_Files.size() != 0) {
    nameList.push_back(getFullPath());
  }
  for (std::vector<Folder::Ptr>::const_iterator iter = m_SubFolders.begin();
       iter != m_SubFolders.end(); ++iter) {
    (*iter)->collectFolderNames(nameList);
  }
}

}  // namespace BSA
