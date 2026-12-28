#include "modinfowithconflictinfo.h"
#include "shared/directoryentry.h"
#include "shared/fileentry.h"
#include "shared/filesorigin.h"
#include "utility.h"
#include <cwctype>
#include <filesystem>
#include <unordered_map>
#include <unordered_set>

#include "iplugingame.h"
#include "moddatachecker.h"
#include "organizercore.h"
#include "qdirfiletree.h"
#include "settings.h"

using namespace MOBase;
using namespace MOShared;
namespace fs = std::filesystem;

ModInfoWithConflictInfo::ModInfoWithConflictInfo(OrganizerCore& core)
    : ModInfo(core), m_FileTree([this]() {
        return QDirFileTree::makeTree(absolutePath());
      }),
      m_Valid([this]() {
        return doIsValid();
      }),
      m_Contents([this]() {
        return doGetContents();
      }),
      m_Conflicts([this]() {
        return doConflictCheck();
      })
{}

void ModInfoWithConflictInfo::clearCaches()
{
  m_Conflicts.invalidate();
}

std::vector<ModInfo::EFlag> ModInfoWithConflictInfo::getFlags() const
{
  std::vector<ModInfo::EFlag> result = std::vector<ModInfo::EFlag>();
  if (hasHiddenFiles()) {
    result.push_back(ModInfo::FLAG_HIDDEN_FILES);
  }
  return result;
}

std::vector<ModInfo::EConflictFlag> ModInfoWithConflictInfo::getConflictFlags() const
{
  std::vector<ModInfo::EConflictFlag> result;
  switch (isConflicted()) {
  case CONFLICT_MIXED: {
    result.push_back(ModInfo::FLAG_CONFLICT_MIXED);
  } break;
  case CONFLICT_OVERWRITE: {
    result.push_back(ModInfo::FLAG_CONFLICT_OVERWRITE);
  } break;
  case CONFLICT_OVERWRITTEN: {
    result.push_back(ModInfo::FLAG_CONFLICT_OVERWRITTEN);
  } break;
  case CONFLICT_REDUNDANT: {
    result.push_back(ModInfo::FLAG_CONFLICT_REDUNDANT);
  } break;
  default: { /* NOP */
  }
  }
  switch (isLooseArchiveConflicted()) {
  case CONFLICT_MIXED: {
    result.push_back(ModInfo::FLAG_ARCHIVE_LOOSE_CONFLICT_OVERWRITE);
    result.push_back(ModInfo::FLAG_ARCHIVE_LOOSE_CONFLICT_OVERWRITTEN);
  } break;
  case CONFLICT_OVERWRITE: {
    result.push_back(ModInfo::FLAG_ARCHIVE_LOOSE_CONFLICT_OVERWRITE);
  } break;
  case CONFLICT_OVERWRITTEN: {
    result.push_back(ModInfo::FLAG_ARCHIVE_LOOSE_CONFLICT_OVERWRITTEN);
  } break;
  default: { /* NOP */
  }
  }
  switch (isArchiveConflicted()) {
  case CONFLICT_MIXED: {
    result.push_back(ModInfo::FLAG_ARCHIVE_CONFLICT_MIXED);
  } break;
  case CONFLICT_OVERWRITE: {
    result.push_back(ModInfo::FLAG_ARCHIVE_CONFLICT_OVERWRITE);
  } break;
  case CONFLICT_OVERWRITTEN: {
    result.push_back(ModInfo::FLAG_ARCHIVE_CONFLICT_OVERWRITTEN);
  } break;
  default: { /* NOP */
  }
  }
  return result;
}

namespace
{
bool hasHiddenExtension(const std::wstring& name)
{
  static const std::wstring extension = ModInfo::s_HiddenExt.toLower().toStdWString();
  return name.size() >= extension.size() &&
         std::equal(extension.begin(), extension.end(), name.end() - extension.size(),
                    [](wchar_t lower, wchar_t c) {
                      return lower == static_cast<wchar_t>(std::towlower(c));
                    });
}
}  // namespace

ModInfoWithConflictInfo::Conflicts ModInfoWithConflictInfo::doConflictCheck() const
{
  Conflicts conflicts;

  bool providesAnything = false;
  bool hasHiddenFiles   = false;
  bool hasVisibleFiles  = false;

  std::vector<int> dataIDs;
  if (m_Core.directoryStructure()->originExists(L"data")) {
    dataIDs.push_back(m_Core.directoryStructure()->getOriginByName(L"data").getID());
  }
  for (const auto& origin : m_Core.managedGame()->secondaryDataDirectories().keys()) {
    if (m_Core.directoryStructure()->originExists(origin.toStdWString())) {
      dataIDs.push_back(
          m_Core.directoryStructure()->getOriginByName(origin.toStdWString()).getID());
    }
  }

  std::wstring const name = ToWString(this->name());

  if (m_Core.directoryStructure()->originExists(name)) {
    FilesOrigin const& origin = m_Core.directoryStructure()->getOriginByName(name);
    std::vector<FileEntryPtr> const files = origin.getFiles();
    std::unordered_set<const DirectoryEntry*> checkedDirs;

    // Mods that conflict usually do so in many files; finding a mod by name for
    // each of them is slow.
    struct OtherMod
    {
      unsigned int index;
      int priority;
    };
    std::unordered_map<OriginID, OtherMod> otherMods;
    const auto otherMod = [&](OriginID id) -> const OtherMod& {
      auto itor = otherMods.find(id);
      if (itor == otherMods.end()) {
        FilesOrigin const& o = m_Core.directoryStructure()->getOriginByID(id);
        itor = otherMods
                   .emplace(id, OtherMod{ModInfo::getIndex(ToQString(o.getName())),
                                         o.getPriority()})
                   .first;
      }
      return itor->second;
    };

    // for all files in this origin
    for (const FileEntryPtr& file : files) {
      if (hasHiddenExtension(file->getName())) {
        hasHiddenFiles = true;
        // skip hidden file conflicts
        continue;
      } else {
        const DirectoryEntry* parent = file->getParent();
        auto hidden                  = false;

        // iterate on all parent directory entries to check for .mohiddden
        while (parent != nullptr) {
          auto insertResult = checkedDirs.insert(parent);

          if (!insertResult.second) {
            // if already present break as we can assume to have checked the parents as
            // well
            break;
          } else {
            if (hasHiddenExtension(parent->getName())) {
              hasHiddenFiles = hidden = true;
              break;
            }
            parent = parent->getParent();
          }
        }
        if (hidden) {
          // skip hidden file conflicts
          continue;
        }
      }

      hasVisibleFiles          = true;
      const auto& alternatives = file->getAlternatives();
      if ((alternatives.empty()) ||
          std::find(dataIDs.begin(), dataIDs.end(), alternatives.back().originID()) !=
              dataIDs.end()) {
        // no alternatives -> no conflict
        providesAnything = true;
      } else {
        // Get the archive data for the current mod
        DataArchiveOrigin archiveData;
        if (file->getOrigin() == origin.getID())
          archiveData = file->getArchive();
        else {
          for (const auto& alt : alternatives) {
            if (alt.originID() == origin.getID()) {
              archiveData = alt.archive();
              break;
            }
          }
        }

        // If this is not the origin then determine the correct overwrite
        if (file->getOrigin() != origin.getID()) {
          unsigned int const altIndex = otherMod(file->getOrigin()).index;
          if (!file->getArchive().isValid()) {
            if (!archiveData.isValid())
              conflicts.m_OverwrittenList.insert(altIndex);
            else
              conflicts.m_ArchiveLooseOverwrittenList.insert(altIndex);
          } else {
            conflicts.m_ArchiveOverwrittenList.insert(altIndex);
          }
        } else {
          providesAnything = true;
        }

        // Sort out the alternatives
        for (const auto& altInfo : alternatives) {
          if (!(std::find(dataIDs.begin(), dataIDs.end(),
                          alternatives.back().originID()) != dataIDs.end()) &&
              (altInfo.originID() != origin.getID())) {
            const OtherMod& other       = otherMod(altInfo.originID());
            unsigned int const altIndex = other.index;
            if (!altInfo.isFromArchive()) {
              if (!archiveData.isValid()) {
                if (origin.getPriority() > other.priority) {
                  conflicts.m_OverwriteList.insert(altIndex);
                } else {
                  conflicts.m_OverwrittenList.insert(altIndex);
                }
              } else {
                conflicts.m_ArchiveLooseOverwrittenList.insert(altIndex);
              }
            } else {
              if (!archiveData.isValid()) {
                conflicts.m_ArchiveLooseOverwriteList.insert(altIndex);
              } else {
                if (archiveData.order() > altInfo.archive().order()) {
                  conflicts.m_ArchiveOverwriteList.insert(altIndex);
                } else if (archiveData.order() < altInfo.archive().order()) {
                  conflicts.m_ArchiveOverwrittenList.insert(altIndex);
                }
              }
            }
          }
        }
      }
    }

    if (!files.empty()) {
      if (hasVisibleFiles && !providesAnything)
        conflicts.m_CurrentConflictState = CONFLICT_REDUNDANT;
      else if (!conflicts.m_OverwriteList.empty() &&
               !conflicts.m_OverwrittenList.empty())
        conflicts.m_CurrentConflictState = CONFLICT_MIXED;
      else if (!conflicts.m_OverwriteList.empty())
        conflicts.m_CurrentConflictState = CONFLICT_OVERWRITE;
      else if (!conflicts.m_OverwrittenList.empty())
        conflicts.m_CurrentConflictState = CONFLICT_OVERWRITTEN;

      if (!conflicts.m_ArchiveOverwriteList.empty() &&
          !conflicts.m_ArchiveOverwrittenList.empty())
        conflicts.m_ArchiveConflictState = CONFLICT_MIXED;
      else if (!conflicts.m_ArchiveOverwriteList.empty())
        conflicts.m_ArchiveConflictState = CONFLICT_OVERWRITE;
      else if (!conflicts.m_ArchiveOverwrittenList.empty())
        conflicts.m_ArchiveConflictState = CONFLICT_OVERWRITTEN;

      if (!conflicts.m_ArchiveLooseOverwrittenList.empty() &&
          !conflicts.m_ArchiveLooseOverwriteList.empty())
        conflicts.m_ArchiveConflictLooseState = CONFLICT_MIXED;
      else if (!conflicts.m_ArchiveLooseOverwrittenList.empty())
        conflicts.m_ArchiveConflictLooseState = CONFLICT_OVERWRITTEN;
      else if (!conflicts.m_ArchiveLooseOverwriteList.empty())
        conflicts.m_ArchiveConflictLooseState = CONFLICT_OVERWRITE;

      conflicts.m_HasHiddenFiles = hasHiddenFiles;
    }
  }

  return conflicts;
}

ModInfoWithConflictInfo::EConflictType ModInfoWithConflictInfo::isConflicted() const
{
  return m_Conflicts.value().m_CurrentConflictState;
}

ModInfoWithConflictInfo::EConflictType
ModInfoWithConflictInfo::isArchiveConflicted() const
{
  return m_Conflicts.value().m_ArchiveConflictState;
}

ModInfoWithConflictInfo::EConflictType
ModInfoWithConflictInfo::isLooseArchiveConflicted() const
{
  return m_Conflicts.value().m_ArchiveConflictLooseState;
}

bool ModInfoWithConflictInfo::isRedundant() const
{
  std::wstring const name = ToWString(this->name());
  if (m_Core.directoryStructure()->originExists(name)) {
    FilesOrigin const& origin = m_Core.directoryStructure()->getOriginByName(name);
    std::vector<FileEntryPtr> files = origin.getFiles();
    bool ignore                     = false;
    for (auto iter = files.begin(); iter != files.end(); ++iter) {
      if ((*iter)->getOrigin(ignore) == origin.getID()) {
        return false;
      }
    }
    return true;
  } else {
    return false;
  }
}

bool ModInfoWithConflictInfo::hasHiddenFiles() const
{
  return m_Conflicts.value().m_HasHiddenFiles;
}

void ModInfoWithConflictInfo::diskContentModified()
{
  m_FileTree.invalidate();
  m_Valid.invalidate();
  m_Contents.invalidate();
}

void ModInfoWithConflictInfo::prefetch()
{
  // Populating the tree to 1-depth (IFileTree is lazy, so size() forces the
  // tree to populate the first level):
  fileTree()->size();
}

bool ModInfoWithConflictInfo::doIsValid() const
{
  auto mdc = m_Core.gameFeatures().gameFeature<ModDataChecker>();

  if (mdc) {
    auto qdirfiletree = fileTree();
    if (mdc->dataLooksValid(qdirfiletree) == ModDataChecker::CheckReturn::VALID) {
      return true;
    }
  }

  // If VFS Root Builder is enabled, a mod with only a Root/ folder is still
  // valid (e.g. SKSE, ENB — files get deployed to the game directory at
  // launch).
  if (const auto* s = Settings::maybeInstance()) {
    const QSettings instanceIni(s->filename(), QSettings::IniFormat);
    if (instanceIni.value("fluorine/vfs_root_builder", true).toBool()) {
      const auto modPath = absolutePath();
      std::error_code ec;
      for (const auto& entry :
           fs::directory_iterator(modPath.toStdString(), ec)) {
        if (entry.is_directory()) {
          auto name = entry.path().filename().string();
          std::transform(name.begin(), name.end(), name.begin(), ::tolower);
          if (name == "root") {
            return true;
          }
        }
      }
    }
  }

  return mdc == nullptr;
}

std::shared_ptr<const IFileTree> ModInfoWithConflictInfo::fileTree() const
{
  return m_FileTree.value();
}

bool ModInfoWithConflictInfo::isValid() const
{
  return m_Valid.value();
}

const std::set<int>& ModInfoWithConflictInfo::getContents() const
{
  return m_Contents.value();
}

bool ModInfoWithConflictInfo::hasContent(int content) const
{
  auto& contents = m_Contents.value();
  return std::find(std::begin(contents), std::end(contents), content) !=
         std::end(contents);
}
