#pragma once

#include <QElapsedTimer>
#include <QThread>

#include <atomic>
#include <functional>

// What the sidebar's and the grid's prints wait for: the picture being
// edited, while it opens, renders, or has an edit's frames coming (half a
// second after the last). Set on the main thread by the Document, read on
// the print worker's (the Mac's AheadGate.waitWhileBusy). A print decodes a
// whole RAW file on the GPU: beside a picture opening, the two slowed each
// other.
class PrintGate
{
public:
    PrintGate() { m_clock.start(); }

    void setBusy(bool busy) { m_busy = busy; }
    // an edit's frame, just drawn
    void frameDrawn() { m_lastFrame = m_clock.elapsed(); }

    bool busy() const { return m_busy || m_clock.elapsed() - m_lastFrame < 500; }

    // Waits while the editor is busy, or until `stop` says the wait is not
    // wanted any more (the print was dropped).
    void waitWhileBusy(const std::function<bool()> &stop) const
    {
        while (!stop() && busy())
            QThread::msleep(20);
    }

private:
    QElapsedTimer m_clock;
    std::atomic<bool> m_busy{false};
    std::atomic<qint64> m_lastFrame{-1000000};
};
