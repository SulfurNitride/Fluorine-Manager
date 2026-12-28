//! BSA reading with parallel extraction

use anyhow::{bail, Context, Result};
use ba2::tes4::{Archive, File as BsaFile, FileCompressionOptions};
use ba2::{ByteSlice, Reader};
use rayon::prelude::*;
use std::collections::HashSet;
use std::path::Path;
use std::sync::atomic::{AtomicUsize, Ordering};
use tracing::debug;

/// Entry for a file in a BSA archive
#[derive(Debug, Clone)]
pub struct BsaFileEntry {
    pub path: String,
}

/// List all files in a BSA archive
pub fn list_files(bsa_path: &Path) -> Result<Vec<BsaFileEntry>> {
    if std::env::var_os("FLUORINE_BSA_FULL_LIST").is_none() {
        match list_files_from_header(bsa_path) {
            Ok(Some(files)) => return Ok(files),
            Ok(None) => {}
            Err(error) => debug!(
                "Header-only BSA listing failed for {}: {error:#}; using the full reader",
                bsa_path.display()
            ),
        }
    }
    list_files_full(bsa_path)
}

/// Lists a TES4-family BSA (versions 103-105) from its directory records and
/// name blocks alone, which sit together at the start of the archive.
///
/// `Archive::read` also visits every file's data to read embedded names, which
/// pages in a large share of the archive: listing a 65 GB Skyrim modlist read
/// 31 GB from disk that way. This reads a few hundred kilobytes per archive.
///
/// Returns `Ok(None)` for layouts it does not handle (no directory or file
/// name strings, an unknown version), so the caller falls back to the full
/// reader, which takes names from the embedded copies instead.
pub fn list_files_from_header(bsa_path: &Path) -> Result<Option<Vec<BsaFileEntry>>> {
    use std::io::Read;

    const HEADER_SIZE: usize = 36;
    const FILE_ENTRY_SIZE: usize = 16;
    const DIRECTORY_STRINGS: u32 = 1 << 0;
    const FILE_STRINGS: u32 = 1 << 1;

    let mut file = std::fs::File::open(bsa_path)
        .with_context(|| format!("Failed to open BSA: {}", bsa_path.display()))?;
    let mut header = [0u8; HEADER_SIZE];
    file.read_exact(&mut header)?;
    let u32_at = |bytes: &[u8], at: usize| -> Result<u32> {
        let slice = bytes
            .get(at..at + 4)
            .context("BSA directory block is truncated")?;
        Ok(u32::from_le_bytes(slice.try_into()?))
    };

    if &header[0..4] != b"BSA\0" {
        return Ok(None);
    }
    let version = u32_at(&header, 4)?;
    let directory_entry_size = match version {
        103 | 104 => 16usize,
        105 => 24usize,
        _ => return Ok(None),
    };
    if u32_at(&header, 8)? as usize != HEADER_SIZE {
        return Ok(None);
    }
    let flags = u32_at(&header, 12)?;
    if flags & DIRECTORY_STRINGS == 0 || flags & FILE_STRINGS == 0 {
        return Ok(None);
    }
    let directory_count = u32_at(&header, 16)? as usize;
    let file_count = u32_at(&header, 20)? as usize;
    let directory_names_len = u32_at(&header, 24)? as usize;
    let file_names_len = u32_at(&header, 28)? as usize;

    // Same offsets as ba2's Header::compute_offsets().
    let file_entries = HEADER_SIZE + directory_entry_size * directory_count;
    let file_names =
        file_entries + directory_names_len + directory_count + FILE_ENTRY_SIZE * file_count;
    let file_data = file_names + file_names_len;
    let archive_size = file.metadata()?.len() as usize;
    if file_data > archive_size {
        bail!("BSA name block extends past the end of the archive");
    }

    let mut block = vec![0u8; file_data - HEADER_SIZE];
    file.read_exact(&mut block)?;
    let at = |offset: usize| offset - HEADER_SIZE;

    let mut counts = Vec::with_capacity(directory_count);
    for index in 0..directory_count {
        // hash (8 bytes), then the directory's file count.
        let entry = at(HEADER_SIZE + index * directory_entry_size);
        counts.push(u32_at(&block, entry + 8)? as usize);
    }

    let mut cursor = at(file_entries);
    let mut directories = Vec::with_capacity(directory_count);
    let mut unterminated_name = false;
    for count in counts {
        // bzstring: length byte (including the terminator), then the bytes.
        let length = *block.get(cursor).context("BSA directory name is truncated")? as usize;
        // The "Invalidation.bsa" that MO2 creates has a folder without a name,
        // not even a terminator.
        unterminated_name |= length == 0;
        let raw = block
            .get(cursor + 1..cursor + length.max(1))
            .context("BSA directory name is truncated")?;
        directories.push((String::from_utf8_lossy(raw), count));
        cursor += 1 + length + FILE_ENTRY_SIZE * count;
    }
    // That archive's header also counts more bytes of folder names than there
    // are. The file names always follow the last directory record.
    if cursor != at(file_names) && !(unterminated_name && cursor < at(file_names)) {
        bail!("BSA directory records do not match the header's name lengths");
    }

    let mut names = block
        .get(cursor..)
        .context("BSA file name block is truncated")?
        .split(|&byte| byte == 0);
    let mut files = Vec::with_capacity(file_count);
    for (directory, count) in directories {
        for _ in 0..count {
            let name = names.next().context("BSA file name block is too short")?;
            let file_name = String::from_utf8_lossy(name);
            // Built exactly as list_files_full() builds it.
            let full_path = if directory.is_empty() || directory == "." {
                file_name.to_string()
            } else {
                format!("{}\\{}", directory, file_name)
            };
            files.push(BsaFileEntry { path: full_path });
        }
    }

    debug!(
        "Listed {} files in BSA {} from its header",
        files.len(),
        bsa_path.display()
    );
    Ok(Some(files))
}

fn list_files_full(bsa_path: &Path) -> Result<Vec<BsaFileEntry>> {
    let (archive, _): (Archive, _) = Archive::read(bsa_path)
        .with_context(|| format!("Failed to open BSA: {}", bsa_path.display()))?;

    let mut files = Vec::new();

    for (dir_key, folder) in archive.iter() {
        let dir_name = String::from_utf8_lossy(dir_key.name().as_bytes());

        for (file_key, _file) in folder.iter() {
            let file_name = String::from_utf8_lossy(file_key.name().as_bytes());

            // Build full path with backslash (BSA convention)
            let full_path = if dir_name.is_empty() || dir_name == "." {
                file_name.to_string()
            } else {
                format!("{}\\{}", dir_name, file_name)
            };

            files.push(BsaFileEntry { path: full_path });
        }
    }

    debug!("Listed {} files in BSA {}", files.len(), bsa_path.display());
    Ok(files)
}

/// Extract a single file from a BSA archive
#[allow(dead_code)]
pub fn extract_file(bsa_path: &Path, file_path: &str) -> Result<Vec<u8>> {
    let (archive, options): (Archive, _) = Archive::read(bsa_path)
        .with_context(|| format!("Failed to open BSA: {}", bsa_path.display()))?;

    // Convert archive options to compression options (includes version info)
    let compression_options: FileCompressionOptions = (&options).into();

    // Normalize to backslashes and split
    let normalized = file_path.replace('/', "\\");
    let (dir_name, file_name) = if let Some(idx) = normalized.rfind('\\') {
        (&normalized[..idx], &normalized[idx + 1..])
    } else {
        ("", normalized.as_str())
    };

    // Search case-insensitively
    for (dir_key, folder) in archive.iter() {
        let current_dir = String::from_utf8_lossy(dir_key.name().as_bytes());

        if current_dir.eq_ignore_ascii_case(dir_name) {
            for (file_key, file) in folder.iter() {
                let current_file = String::from_utf8_lossy(file_key.name().as_bytes());

                if current_file.eq_ignore_ascii_case(file_name) {
                    // Extract with decompression if needed (uses version from archive options)
                    let data = if file.is_decompressed() {
                        file.as_bytes().to_vec()
                    } else {
                        file.decompress(&compression_options)?.as_bytes().to_vec()
                    };
                    return Ok(data);
                }
            }
        }
    }

    bail!(
        "File not found in BSA: {} (dir='{}', file='{}')",
        file_path,
        dir_name,
        file_name
    )
}

/// Extract multiple files from a BSA archive in a single parallel pass.
/// Opens the archive once, collects matching entries, then decompresses
/// and writes them in parallel using rayon.
/// `wanted` should contain lowercase backslash-separated paths.
pub fn extract_files_batch<F>(
    bsa_path: &Path,
    wanted: &HashSet<String>,
    callback: F,
) -> Result<usize>
where
    F: Fn(&str, Vec<u8>) -> Result<()> + Send + Sync,
{
    let (archive, options): (Archive, _) = Archive::read(bsa_path)
        .with_context(|| format!("Failed to open BSA: {}", bsa_path.display()))?;

    let compression_options: FileCompressionOptions = (&options).into();

    // Collect matching entries with references to file data
    let mut entries: Vec<(String, &BsaFile)> = Vec::new();
    for (dir_key, folder) in archive.iter() {
        let dir_name = String::from_utf8_lossy(dir_key.name().as_bytes());

        for (file_key, file) in folder.iter() {
            let file_name = String::from_utf8_lossy(file_key.name().as_bytes());

            let full_path = if dir_name.is_empty() || dir_name == "." {
                file_name.to_string()
            } else {
                format!("{}\\{}", dir_name, file_name)
            };

            let lookup = full_path.to_lowercase();
            if wanted.contains(&lookup) {
                entries.push((full_path, file));
            }
        }
    }

    // Decompress + write in parallel
    let extracted = AtomicUsize::new(0);
    entries
        .par_iter()
        .try_for_each(|(path, file)| -> Result<()> {
            let data = if file.is_decompressed() {
                file.as_bytes().to_vec()
            } else {
                file.decompress(&compression_options)?.as_bytes().to_vec()
            };

            callback(path, data)?;
            extracted.fetch_add(1, Ordering::Relaxed);
            Ok(())
        })?;

    let count = extracted.load(Ordering::Relaxed);
    debug!(
        "Batch extracted {} of {} wanted files from BSA {}",
        count,
        wanted.len(),
        bsa_path.display()
    );
    Ok(count)
}
