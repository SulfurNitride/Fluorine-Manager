#include <bsatk/bsaarchive.h>

#include <gtest/gtest.h>

#include <array>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>
#include <utility>
#include <vector>

namespace fs = std::filesystem;

namespace
{

class TempRoot
{
public:
  TempRoot()
  {
    char path[] = "/tmp/fluorine-bsatk-XXXXXX";
    if (const char* result = mkdtemp(path); result != nullptr) {
      m_path = result;
    }
  }

  ~TempRoot()
  {
    std::error_code error;
    fs::remove_all(m_path, error);
  }

  const fs::path& path() const { return m_path; }

private:
  fs::path m_path;
};

fs::path fixture(const char* name)
{
  return fs::path(FLUORINE_TEST_SOURCE_DIR) / "libs/libbsarch/examples" / name;
}

void expectArchiveExtracts(const char* archiveName)
{
  TempRoot temp;
  ASSERT_FALSE(temp.path().empty());

  BSA::Archive archive;
  ASSERT_EQ(archive.read(fixture(archiveName).string().c_str(), false),
            BSA::ERROR_NONE);

  const fs::path output = temp.path() / "output";
  EXPECT_EQ(archive.extractAll(
                output.string().c_str(), [](int, std::string) { return true; },
                false),
            BSA::ERROR_NONE);

  const fs::path extracted = output / "textures" / "grass" / "test.dds";
  ASSERT_TRUE(fs::is_regular_file(extracted));
  EXPECT_GT(fs::file_size(extracted), 4u);

  std::ifstream stream(extracted, std::ios::binary);
  std::array<char, 4> magic{};
  stream.read(magic.data(), magic.size());
  EXPECT_EQ(std::string(magic.data(), magic.size()), "DDS ");

  for (const auto& entry : fs::recursive_directory_iterator(output)) {
    EXPECT_EQ(entry.path().filename().string().find('\\'), std::string::npos)
        << entry.path();
  }
}

template <typename T>
void append(std::string& out, T value)
{
  out.append(reinterpret_cast<const char*>(&value), sizeof(value));
}

// Writes an uncompressed Skyrim SE archive with one file per folder, keeping the
// folder records in the given order. Each file contains its folder's name.
void writeArchive(const fs::path& path,
                  const std::vector<std::pair<std::string, std::string>>& files)
{
  constexpr std::size_t HeaderSize = 36, FolderRecordSize = 24, FileRecordSize = 16;

  std::string names;
  std::size_t folderNamesLength = 0;
  for (const auto& [folder, name] : files) {
    names += name + '\0';
    folderNamesLength += folder.size() + 1;
  }

  std::size_t block = HeaderSize + files.size() * FolderRecordSize;
  std::size_t data  = block + folderNamesLength +
                     files.size() * (1 + FileRecordSize) + names.size();

  std::string header("BSA\0", 4), folders, blocks, contents;
  for (const std::size_t value :
       {std::size_t{105}, HeaderSize, std::size_t{3}, files.size(), files.size(),
        folderNamesLength, names.size(), std::size_t{0}}) {
    append(header, static_cast<std::uint32_t>(value));
  }
  for (const auto& [folder, name] : files) {
    append(folders, std::uint64_t{0});
    append(folders, std::uint32_t{1});
    append(folders, std::uint32_t{0});
    append(folders, static_cast<std::uint64_t>(block + names.size()));

    append(blocks, static_cast<std::uint8_t>(folder.size() + 1));
    blocks += folder + '\0';
    append(blocks, std::uint64_t{0});
    append(blocks, static_cast<std::uint32_t>(folder.size()));
    append(blocks, static_cast<std::uint32_t>(data + contents.size()));
    contents += folder;
    block += 1 + folder.size() + 1 + FileRecordSize;
  }

  std::ofstream stream(path, std::ios::binary);
  stream << header << folders << blocks << names << contents;
}

}  // namespace

TEST(BsatkExtraction, ExtractsBsaWithNativeDirectorySeparators)
{
  expectArchiveExtracts("test_read.bsa");
}

TEST(BsatkExtraction, ExtractsBa2WithNativeDirectorySeparators)
{
  expectArchiveExtracts("test_read.ba2");
}

TEST(BsatkExtraction, ReportsOutputDirectoryFailures)
{
  TempRoot temp;
  ASSERT_FALSE(temp.path().empty());

  const fs::path output = temp.path() / "not-a-directory";
  {
    std::ofstream stream(output);
    ASSERT_TRUE(stream.is_open());
  }

  BSA::Archive archive;
  ASSERT_EQ(archive.read(fixture("test_read.bsa").string().c_str(), false),
            BSA::ERROR_NONE);
  EXPECT_EQ(archive.extractAll(
                output.string().c_str(), [](int, std::string) { return true; },
                false),
            BSA::ERROR_ACCESSFAILED);
}

TEST(BsatkExtraction, FindsFilesWhenASubfolderIsStoredBeforeItsParent)
{
  TempRoot temp;
  ASSERT_FALSE(temp.path().empty());

  const std::vector<std::pair<std::string, std::string>> files = {
      {"textures\\landscape\\roads", "road01.dds"},
      {"textures\\landscape\\trees", "tree01.dds"},
      {"textures\\landscape", "dirt02.dds"},
      {"textures\\landscape\\grass", "grass01.dds"},
      {"textures", "root.dds"},
  };
  const fs::path path = temp.path() / "order.bsa";
  writeArchive(path, files);

  BSA::Archive archive;
  const auto result = archive.read(path.string().c_str(), false);
  ASSERT_TRUE(result == BSA::ERROR_NONE || result == BSA::ERROR_INVALIDHASHES);

  for (const auto& [folder, name] : files) {
    const std::string wanted = folder + "\\" + name;
    const auto file          = archive.findFile(wanted);
    ASSERT_NE(file, nullptr) << wanted;
    std::vector<unsigned char> data;
    ASSERT_EQ(archive.extractToMemory(file, data), BSA::ERROR_NONE) << wanted;
    EXPECT_EQ(std::string(data.begin(), data.end()), folder);
  }

  const auto root = archive.getRoot();
  EXPECT_EQ(root->countFiles(), files.size());
  ASSERT_EQ(root->getNumSubFolders(), 1u);
  const auto textures = root->getSubFolder(0);
  ASSERT_EQ(textures->getNumSubFolders(), 1u);
  EXPECT_EQ(textures->getSubFolder(0)->getFullPath(), "textures\\landscape");
  EXPECT_EQ(textures->getSubFolder(0)->getNumSubFolders(), 3u);
}
