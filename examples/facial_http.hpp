#pragma once
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <winhttp.h>
#include <chrono>
#include <condition_variable>
#include <deque>
#include <mutex>
#include <thread>
#include <vector>
#include <string>
#include <stdexcept>

namespace facial_demo {
// Sample-only HTTP transport. Worker owns byte buffers, never scene references.
// WinHTTP is asynchronous so cancel may safely close a pending request. The
// worker keeps callback context alive through the final HANDLE_CLOSING event.
class HttpStream {
    struct Handle{HINTERNET h=nullptr;~Handle(){if(h)WinHttpCloseHandle(h);}};
    static bool localBridgeListening() {
        Handle session{WinHttpOpen(L"WebEngineFacial/1", WINHTTP_ACCESS_TYPE_NO_PROXY, nullptr, nullptr, 0)};
        if (!session.h || !WinHttpSetTimeouts(session.h, 300, 300, 300, 300)) return false;
        Handle connection{WinHttpConnect(session.h, L"127.0.0.1", 8766, 0)};
        if (!connection.h) return false;
        Handle request{WinHttpOpenRequest(connection.h, L"HEAD", L"/", nullptr, nullptr,
                                          WINHTTP_DEFAULT_ACCEPT_TYPES, 0)};
        // Any HTTP response also permits compatibility with a manually started bridge.
        return request.h && WinHttpSendRequest(request.h, nullptr, 0, nullptr, 0, 0, 0) &&
               WinHttpReceiveResponse(request.h, nullptr);
    }
    void ensureLocalBridge(std::stop_token stop) {
        if (stop.stop_requested() || localBridgeListening()) return;
        wchar_t systemDirectory[MAX_PATH];
        const auto length = GetSystemDirectoryW(systemDirectory, MAX_PATH);
        if (!length || length >= MAX_PATH) throw std::runtime_error("Could not locate the Windows task scheduler");
        const auto scheduler = std::wstring(systemDirectory, length) + L"\\schtasks.exe";
        std::wstring command = L"schtasks.exe /Run /TN \"\\WebEngine Facial Studio\"";
        STARTUPINFOW startup{};
        startup.cb = sizeof(startup);
        PROCESS_INFORMATION process{};
        if (!CreateProcessW(scheduler.c_str(), command.data(), nullptr, nullptr, FALSE,
                            CREATE_NO_WINDOW, nullptr, nullptr, &startup, &process)) {
            throw std::runtime_error("Could not start the WebEngine Facial Studio task");
        }
        CloseHandle(process.hThread);
        CloseHandle(process.hProcess);
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(15);
        while (!stop.stop_requested() && std::chrono::steady_clock::now() < deadline) {
            if (localBridgeListening()) return;
            std::unique_lock lock(mutex_);
            changed_.wait_for(lock, std::chrono::milliseconds(200), [&]{ return stop.stop_requested(); });
        }
        if (!stop.stop_requested()) {
            throw std::runtime_error("Local bridge unavailable. Run scripts/install-facial-studio-local.ps1.");
        }
    }
    struct Completion {
        std::mutex mutex;std::condition_variable changed;
        DWORD status=0,error=0,bytes=0;bool closed=false;
        static void CALLBACK callback(HINTERNET,DWORD_PTR context,DWORD event,void* info,DWORD length) noexcept {
            auto* self=reinterpret_cast<Completion*>(context);if(!self)return;
            std::lock_guard lock(self->mutex);
            if(event==WINHTTP_CALLBACK_STATUS_HANDLE_CLOSING)self->closed=true;
            else if(event==WINHTTP_CALLBACK_STATUS_REQUEST_ERROR)self->error=info?static_cast<WINHTTP_ASYNC_RESULT*>(info)->dwError:ERROR_INVALID_DATA;
            else if(event==WINHTTP_CALLBACK_STATUS_SENDREQUEST_COMPLETE||event==WINHTTP_CALLBACK_STATUS_HEADERS_AVAILABLE||event==WINHTTP_CALLBACK_STATUS_READ_COMPLETE){self->status=event;self->bytes=length;}
            self->changed.notify_all(); // Last access remains under the mutex.
        }
        DWORD wait(DWORD expected){
            std::unique_lock lock(mutex);changed.wait(lock,[&]{return status==expected||error||closed;});
            if(error||closed)throw std::runtime_error("Bridge operation interrupted");
            const auto result=bytes;status=0;return result;
        }
        void drain(){std::unique_lock lock(mutex);changed.wait(lock,[&]{return closed;});}
    };
    std::jthread worker_;
    std::mutex mutex_;
    std::condition_variable changed_;
    std::deque<std::string> lines_;
    HINTERNET request_=nullptr;
    bool done_=false;
    std::string error_;
public:
    ~HttpStream(){cancel();}
    void cancel(){
        worker_.request_stop();
        {std::lock_guard lock(mutex_);if(request_){WinHttpCloseHandle(request_);request_=nullptr;}}
        changed_.notify_all();if(worker_.joinable())worker_.join();
        std::lock_guard lock(mutex_);lines_.clear();error_.clear();done_=false;
    }
    void start(std::wstring url,std::vector<std::byte> wav={},bool managedLocal=false){
        cancel();worker_=std::jthread([this,url=std::move(url),wav=std::move(wav),managedLocal](std::stop_token stop) mutable {
            HINTERNET request=nullptr;Handle session,connection;Completion completion;bool callbacks=false;
            try{
                if(managedLocal)ensureLocalBridge(stop);
                if(stop.stop_requested()){std::lock_guard lock(mutex_);done_=true;return;}
                URL_COMPONENTS parts{};parts.dwStructSize=sizeof(parts);parts.dwHostNameLength=parts.dwUrlPathLength=parts.dwExtraInfoLength=DWORD(-1);
                if(!WinHttpCrackUrl(url.c_str(),0,0,&parts))throw std::runtime_error("Invalid bridge URL");
                if(parts.nScheme!=INTERNET_SCHEME_HTTP&&parts.nScheme!=INTERNET_SCHEME_HTTPS)throw std::runtime_error("Bridge must use HTTP(S)");
                const std::wstring hostname(parts.lpszHostName,parts.dwHostNameLength);
                std::wstring path(parts.lpszUrlPath,parts.dwUrlPathLength);if(parts.dwExtraInfoLength)path.append(parts.lpszExtraInfo,parts.dwExtraInfoLength);if(path.empty())path=L"/";
                session.h=WinHttpOpen(L"WebEngineFacial/1",WINHTTP_ACCESS_TYPE_NO_PROXY,nullptr,nullptr,WINHTTP_FLAG_ASYNC);
                if(!session.h)throw std::runtime_error("Could not open HTTP session");
                if(!WinHttpSetTimeouts(session.h,2000,2000,3000,managedLocal?180000:15000))throw std::runtime_error("Could not set HTTP timeouts");
                connection.h=WinHttpConnect(session.h,hostname.c_str(),parts.nPort,0);
                if(!connection.h)throw std::runtime_error("Could not open bridge connection");
                request=WinHttpOpenRequest(connection.h,wav.empty()?L"GET":L"POST",path.c_str(),nullptr,nullptr,WINHTTP_DEFAULT_ACCEPT_TYPES,parts.nScheme==INTERNET_SCHEME_HTTPS?WINHTTP_FLAG_SECURE:0);
                if(!request)throw std::runtime_error("Could not create bridge request");
                DWORD_PTR context=reinterpret_cast<DWORD_PTR>(&completion);
                if(!WinHttpSetOption(request,WINHTTP_OPTION_CONTEXT_VALUE,&context,sizeof(context)))throw std::runtime_error("Could not bind request context");
                if(WinHttpSetStatusCallback(request,Completion::callback,WINHTTP_CALLBACK_FLAG_ALL_NOTIFICATIONS,0)==WINHTTP_INVALID_STATUS_CALLBACK)throw std::runtime_error("Could not bind request callbacks");callbacks=true;
                {std::lock_guard lock(mutex_);request_=request;}
                // Initiation and cancellation cannot interleave. Callbacks take only
                // Completion's mutex, including callbacks made inside an API call.
                auto issue=[&](auto action){std::lock_guard lock(mutex_);if(stop.stop_requested()||request_!=request)throw std::runtime_error("Bridge cancelled");if(!action()&&GetLastError()!=ERROR_IO_PENDING)throw std::runtime_error("Audio2Face bridge unavailable");};
                issue([&]{return WinHttpSendRequest(request,L"Content-Type: audio/wav\r\n",DWORD(-1),wav.empty()?nullptr:wav.data(),DWORD(wav.size()),DWORD(wav.size()),context);});
                completion.wait(WINHTTP_CALLBACK_STATUS_SENDREQUEST_COMPLETE);
                issue([&]{return WinHttpReceiveResponse(request,nullptr);});completion.wait(WINHTTP_CALLBACK_STATUS_HEADERS_AVAILABLE);
                DWORD status=0,size=sizeof(status);
                issue([&]{return WinHttpQueryHeaders(request,WINHTTP_QUERY_STATUS_CODE|WINHTTP_QUERY_FLAG_NUMBER,nullptr,&status,&size,nullptr);});
                if(status==503 && managedLocal)throw std::runtime_error("Audio2Face startup failed. See build/facial-studio-local/studio.log.");
                if(status!=200)throw std::runtime_error("Audio2Face bridge returned HTTP "+std::to_string(status));
                std::string pending;char bytes[8192];
                while(!stop.stop_requested()){
                    issue([&]{return WinHttpReadData(request,bytes,sizeof(bytes),nullptr);});const auto count=completion.wait(WINHTTP_CALLBACK_STATUS_READ_COMPLETE);if(!count)break;
                    pending.append(bytes,count);if(pending.size()>2*1024*1024)throw std::runtime_error("Bridge message exceeds budget");
                    std::size_t split;
                    while((split=pending.find('\n'))!=std::string::npos){auto line=pending.substr(0,split);pending.erase(0,split+1);if(line.empty())continue;
                        std::unique_lock lock(mutex_);changed_.wait(lock,[&]{return lines_.size()<16||stop.stop_requested();});if(stop.stop_requested())break;lines_.push_back(std::move(line));}
                }
                if(!stop.stop_requested()&&!pending.empty())throw std::runtime_error("Truncated bridge message");
            }catch(const std::exception& e){std::lock_guard lock(mutex_);if(!stop.stop_requested())error_=e.what();}
            {
                std::lock_guard lock(mutex_);
                if(request_==request&&request_){WinHttpCloseHandle(request_);request_=nullptr;}
                else if(request&&!callbacks)WinHttpCloseHandle(request);
            }
            if(request&&callbacks)completion.drain();
            {std::lock_guard lock(mutex_);done_=true;}changed_.notify_all();
        });
    }
    std::string front(){std::lock_guard lock(mutex_);return lines_.empty()?std::string{}:lines_.front();}
    void pop(){std::lock_guard lock(mutex_);if(!lines_.empty())lines_.pop_front();changed_.notify_all();}
    bool done(){std::lock_guard lock(mutex_);return done_&&lines_.empty();}
    std::string error(){std::lock_guard lock(mutex_);return error_;}
};
}
