#pragma once

#ifdef _WIN32
#include "../src/audio.h"
#include <windows.h>
#include <mmsystem.h>
#include <process.h>
#include <deque>
#include <iostream>
#include <stdexcept>
#include <utility>

// The console only pushes degrees. The worker owns the synth and the device.
class LivePlayer {
    struct Guard {
        CRITICAL_SECTION& cs;
        explicit Guard(CRITICAL_SECTION& lock) : cs(lock) { EnterCriticalSection(&cs); }
        ~Guard() { LeaveCriticalSection(&cs); }
    };
    struct Block {
        std::vector<std::int16_t> pcm;
        WAVEHDR head{}, tail{};
    };
    CRITICAL_SECTION lock{};
    std::deque<std::vector<int>> queue;
    std::uint64_t selected=0;
    HANDLE quit=nullptr, worker=nullptr;
    music::MusicStream stream;
    const std::size_t runway;

    struct Device {
        HWAVEOUT out=nullptr;
        HANDLE done=CreateEventW(nullptr,FALSE,FALSE,nullptr);
        Block blocks[2];
        ~Device() {
            if (out) {
                waveOutReset(out);
                for (auto& b : blocks) {
                    release(b.head);
                    release(b.tail);
                }
                waveOutClose(out);
            }
            if (done) CloseHandle(done);
        }
        void open() {
            WAVEFORMATEX format{WAVE_FORMAT_PCM,2,44100,176400,4,16,0};
            if (!done || waveOutOpen(&out,WAVE_MAPPER,&format,reinterpret_cast<DWORD_PTR>(done),
                                     0,CALLBACK_EVENT)!=MMSYSERR_NOERROR)
                throw std::runtime_error("无法打开立体声音频设备。");
        }
        void release(WAVEHDR& h) {
            if (h.dwFlags & WHDR_PREPARED) waveOutUnprepareHeader(out,&h,sizeof h);
        }
        void submit(WAVEHDR& h, std::int16_t* data, std::size_t count) {
            h={};
            h.lpData=reinterpret_cast<LPSTR>(data);
            h.dwBufferLength=static_cast<DWORD>(count*sizeof(*data));
            if (waveOutPrepareHeader(out,&h,sizeof h)!=MMSYSERR_NOERROR ||
                waveOutWrite(out,&h,sizeof h)!=MMSYSERR_NOERROR)
                throw std::runtime_error("音频缓冲区提交失败。");
        }
    };

    void run() {
        Device device;
        device.open();
        HANDLE signals[]={quit,device.done};
        unsigned slot=0;
        while (WaitForSingleObject(quit,0)==WAIT_TIMEOUT) {
            auto& b=device.blocks[slot];
            device.release(b.head);
            device.release(b.tail);
            std::vector<int> next;
            {
                Guard guard(lock);
                if (!queue.empty()) {
                    next=std::move(queue.front());
                    queue.pop_front();
                }
                ++selected;
            }
            b.pcm=stream.pull(next);
            if (WaitForSingleObject(quit,0)!=WAIT_TIMEOUT) return;
            // Slower tempi take proportionally longer to render.
            const auto split=b.pcm.size()-runway;
            if (selected>1 && (device.blocks[1-slot].tail.dwFlags & WHDR_DONE))
                std::cerr << "\n音频预渲染超时，播放可能有间断。\n";
            device.submit(b.head,b.pcm.data(),split);
            device.submit(b.tail,b.pcm.data()+split,b.pcm.size()-split);
            while (!(b.head.dwFlags & WHDR_DONE)) {
                const auto r=WaitForMultipleObjects(2,signals,FALSE,INFINITE);
                if (r==WAIT_OBJECT_0) return;
                if (r!=WAIT_OBJECT_0+1) throw std::runtime_error("无法等待音频设备。");
            }
            slot=1-slot;
        }
    }
    static unsigned __stdcall entry(void* p) {
        auto& player=*static_cast<LivePlayer*>(p);
        try { player.run(); }
        catch (const std::exception& e) { std::cerr << "\n" << e.what() << "\n"; }
        return 0;
    }
public:
    LivePlayer(int bpm,unsigned seed,music::Sound sound) : stream(bpm,seed,sound),
        runway(2ull*(44100*180/(bpm<120 ? bpm : 120))) {
        quit=CreateEventW(nullptr,TRUE,FALSE,nullptr);
        if (!quit) throw std::runtime_error("无法初始化播放器。");
        InitializeCriticalSection(&lock);
    }
    LivePlayer(const LivePlayer&)=delete;
    ~LivePlayer() {
        SetEvent(quit);
        if (worker) { WaitForSingleObject(worker,INFINITE); CloseHandle(worker); }
        DeleteCriticalSection(&lock);
        CloseHandle(quit);
    }
    std::uint64_t enqueue(std::vector<int> input) {
        Guard guard(lock);
        if (worker && WaitForSingleObject(worker,0)!=WAIT_TIMEOUT)
            throw std::runtime_error("播放已停止，请输入 x 后重新启动。");
        queue.push_back(std::move(input));
        if (!worker) {
            worker=reinterpret_cast<HANDLE>(_beginthreadex(nullptr,0,entry,this,0,nullptr));
            if (!worker) { queue.pop_back(); throw std::runtime_error("无法启动播放线程。"); }
        }
        return selected+queue.size();
    }
};
#endif
