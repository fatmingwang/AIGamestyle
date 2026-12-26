#pragma once
#include <QStringList>

#include <atomic>

// instruments.py, kept running: its libraries and the recorded sounds it has read stay in memory, so a changed note is
// heard in half a second and not in two. It starts with the first job, ends with ComfyLive, and by itself after ten idle minutes.
namespace TrackPlayer {
// One job ("play" and its options), done by the one helper, after any other. From any thread but the helper's. False: why.
bool ask(const QString& python, const QString& script, const QStringList& job, const std::atomic<bool>& cancel, QString* why);
}
