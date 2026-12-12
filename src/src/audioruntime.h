#pragma once

#include <QList>
#include <QString>
#include <QStringList>

#include <functional>

// DirectX June 2010 redistributable DLLs, installed the way winetricks'
// d3dx9, d3dx10, d3dx11_42, d3dx11_43, d3dcompiler_42, d3dcompiler_43, xact
// and xact_x64 verbs install them: cabextract only, no DXSETUP.

// Runs a host program (cabextract) and returns its exit code.
using HostRunner = std::function<int(const QString& program, const QStringList& args)>;

// Runs `program` with Fluorine's bundled-library environment undone.
int runHostTool(const QString& program, const QStringList& args);

// One winetricks verb: the cabinets matching each `cabFilters` entry plus the
// architecture (e.g. "*_xact_*" -> "*_xact_*x86*") are pulled out of the
// redist, then the files matching `dllPatterns` are pulled out of those.
struct RedistComponent
{
  QString name;
  QStringList cabFilters;
  QStringList dllPatterns;
};

// The verbs Fluorine installs, in winetricks order.
QList<RedistComponent> winetricksDirectXComponents();
// Just xact + xact_x64.
QList<RedistComponent> winetricksXactComponents();

// Extracts `components` from the redist: x86 into syswow64, x64 into system32.
// Any differently-cased copy already there is replaced. `installed64` and
// `installed32` receive the file names written.
bool extractRedistDlls(const QString& cabextract, const QString& redist,
                       const QString& prefix, const QString& workDir,
                       const QList<RedistComponent>& components, QString& error,
                       QStringList* installed64 = nullptr,
                       QStringList* installed32 = nullptr,
                       const HostRunner& run = runHostTool);

// The DLLs winetricks' xact verbs register with regsvr32: xactengine* and
// xaudio2_0..xaudio2_7, from `installed`.
QStringList xactDllsToRegister(const QStringList& installed);

// Fluorine 0.4.1 nightlies installed an "audio guard" over the 64-bit
// X3DAudio1_7.dll that forwarded to x3daudio1_7_ms.dll. Removes the guard and
// x3daudio1_7_ms.dll. Sets `removed` when anything was deleted, in which case
// Microsoft's XACT DLLs must be extracted again.
bool removeAudioGuard(const QString& prefix, bool& removed, QString& error);

// True for prefixes set up by Fluorine 0.4.x with its bundled FAudio, which
// must be recreated to use Microsoft's audio runtime.
bool prefixUsesBundledFAudio(const QString& prefix);
