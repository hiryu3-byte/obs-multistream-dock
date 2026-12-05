#include "speed-test.hpp"

#include <algorithm>
#include <chrono>
#include <mutex>
#include <random>

namespace msd {

using Clock = std::chrono::steady_clock;

SpeedTest::~SpeedTest()
{
	Cancel();
}

void SpeedTest::Cancel()
{
	cancel_ = true;
	if (thread_.joinable())
		thread_.join();
}

void SpeedTest::Start(const std::string &url, Progress progress, Done done, int seconds, int connections)
{
	if (running_)
		return;
	if (thread_.joinable())
		thread_.join();
	cancel_ = false;
	running_ = true;
	thread_ = std::thread(&SpeedTest::Run, this, url, std::move(progress), std::move(done), seconds, connections);
}

void SpeedTest::Run(std::string url, Progress progress, Done done, int seconds, int connections)
{
	std::atomic<bool> stop{false};
	std::atomic<uint64_t> sent{0};
	std::mutex errMutex;
	std::string firstError;

	std::vector<std::thread> workers;
	for (int i = 0; i < connections; i++)
		workers.emplace_back([&] {
			std::string e = UploadWorker(url, stop, sent);
			if (!e.empty()) {
				std::lock_guard<std::mutex> lock(errMutex);
				if (firstError.empty())
					firstError = e;
			}
		});

	// Skip the first 2 s (TCP slow start), then measure the sustained rate.
	const auto begin = Clock::now();
	const auto warmup = begin + std::chrono::seconds(2);
	const auto end = begin + std::chrono::seconds(seconds);
	uint64_t warmBytes = 0;
	Clock::time_point warmAt{};
	bool warmed = false;
	double kbps = 0;

	while (Clock::now() < end && !cancel_) {
		std::this_thread::sleep_for(std::chrono::milliseconds(250));
		const auto now = Clock::now();
		if (!warmed && now >= warmup) {
			warmed = true;
			warmBytes = sent;
			warmAt = now;
		}
		if (warmed) {
			double secs = std::chrono::duration<double>(now - warmAt).count();
			if (secs > 0.5)
				kbps = (sent - warmBytes) * 8.0 / 1000.0 / secs;
		}
		double fraction = std::chrono::duration<double>(now - begin).count() / seconds;
		if (progress)
			progress(kbps, std::min(1.0, fraction));

		std::lock_guard<std::mutex> lock(errMutex);
		if (!firstError.empty() && sent == 0)
			break; // nothing is getting through - stop early
	}

	stop = true;
	for (auto &t : workers)
		t.join();

	std::string error;
	if (cancel_)
		error = "Cancelled.";
	else if (kbps <= 0)
		error = firstError.empty() ? std::string("No data could be uploaded.") : firstError;

	running_ = false;
	if (done)
		done(error.empty() ? kbps : 0, error);
}

// Random bytes so nothing along the way can compress the upload.
static const std::vector<char> &Payload()
{
	static std::vector<char> data = [] {
		std::vector<char> d(256 * 1024);
		std::mt19937 rng(12345);
		for (auto &c : d)
			c = (char)(rng() & 0xff);
		return d;
	}();
	return data;
}

static constexpr uint64_t kBodyBytes = 50ull * 1024 * 1024; // per request

} // namespace msd

// ===================================================================================
#ifdef _WIN32
// WinHTTP: part of Windows, so no extra DLLs to ship.
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <winhttp.h>

namespace msd {

static std::wstring Widen(const std::string &s)
{
	if (s.empty())
		return {};
	int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), nullptr, 0);
	std::wstring w(n, L'\0');
	MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), &w[0], n);
	return w;
}

std::string UploadWorker(const std::string &url, std::atomic<bool> &stop, std::atomic<uint64_t> &sent)
{
	std::wstring wurl = Widen(url);
	URL_COMPONENTS uc = {};
	uc.dwStructSize = sizeof(uc);
	wchar_t host[256] = {}, path[1024] = {};
	uc.lpszHostName = host;
	uc.dwHostNameLength = 255;
	uc.lpszUrlPath = path;
	uc.dwUrlPathLength = 1023;
	if (!WinHttpCrackUrl(wurl.c_str(), 0, 0, &uc))
		return "Invalid speed test URL.";

	HINTERNET session = WinHttpOpen(L"obs-multistream-dock/1.0", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME,
					WINHTTP_NO_PROXY_BYPASS, 0);
	if (!session)
		return "Could not start WinHTTP.";
	HINTERNET connect = WinHttpConnect(session, host, uc.nPort, 0);
	if (!connect) {
		WinHttpCloseHandle(session);
		return "Could not reach the speed test server.";
	}

	std::string error;
	const auto &payload = Payload();
	const DWORD flags = uc.nScheme == INTERNET_SCHEME_HTTPS ? WINHTTP_FLAG_SECURE : 0;

	while (!stop) {
		HINTERNET req = WinHttpOpenRequest(connect, L"POST", path, nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES,
						   flags);
		if (!req) {
			error = "Could not create the upload request.";
			break;
		}
		const wchar_t *headers = L"Content-Type: application/octet-stream\r\n";
		if (!WinHttpSendRequest(req, headers, (DWORD)-1L, WINHTTP_NO_REQUEST_DATA, 0, (DWORD)kBodyBytes, 0)) {
			error = "Couldn't connect to the speed test server (error " + std::to_string(GetLastError()) + ").";
			WinHttpCloseHandle(req);
			break;
		}
		uint64_t left = kBodyBytes;
		bool ok = true;
		while (left > 0 && !stop) {
			DWORD chunk = (DWORD)std::min<uint64_t>(left, payload.size());
			DWORD written = 0;
			if (!WinHttpWriteData(req, payload.data(), chunk, &written)) {
				ok = false;
				break;
			}
			sent += written;
			left -= written;
		}
		if (ok && left == 0)
			WinHttpReceiveResponse(req, nullptr);
		WinHttpCloseHandle(req); // closing mid-body aborts the request, which is what we want on stop
		if (!ok && !stop) {
			error = "The upload was interrupted (error " + std::to_string(GetLastError()) + ").";
			break;
		}
	}

	WinHttpCloseHandle(connect);
	WinHttpCloseHandle(session);
	return error;
}

} // namespace msd

// ===================================================================================
#else
// libcurl on Linux / macOS.
#include <curl/curl.h>
#include <cstring>

namespace msd {

namespace {
struct CurlCtx {
	std::atomic<bool> *stop;
	std::atomic<uint64_t> *sent;
	uint64_t left;
	size_t offset;
};

size_t ReadCb(char *buf, size_t size, size_t nitems, void *user)
{
	auto *c = static_cast<CurlCtx *>(user);
	if (*c->stop)
		return CURL_READFUNC_ABORT;
	const auto &payload = Payload();
	size_t n = std::min<uint64_t>({(uint64_t)size * nitems, c->left, (uint64_t)(payload.size() - c->offset)});
	memcpy(buf, payload.data() + c->offset, n);
	c->offset = (c->offset + n) % payload.size();
	c->left -= n;
	*c->sent += n;
	return n;
}

size_t DiscardCb(char *, size_t size, size_t nmemb, void *)
{
	return size * nmemb;
}
} // namespace

std::string UploadWorker(const std::string &url, std::atomic<bool> &stop, std::atomic<uint64_t> &sent)
{
	static std::once_flag once;
	std::call_once(once, [] { curl_global_init(CURL_GLOBAL_DEFAULT); });

	std::string error;
	while (!stop) {
		CURL *curl = curl_easy_init();
		if (!curl)
			return "Could not start libcurl.";
		CurlCtx ctx{&stop, &sent, kBodyBytes, 0};
		struct curl_slist *hdr = curl_slist_append(nullptr, "Content-Type: application/octet-stream");
		curl_easy_setopt(curl, CURLOPT_URL, url.c_str());
		curl_easy_setopt(curl, CURLOPT_POST, 1L);
		curl_easy_setopt(curl, CURLOPT_HTTPHEADER, hdr);
		curl_easy_setopt(curl, CURLOPT_POSTFIELDSIZE_LARGE, (curl_off_t)kBodyBytes);
		curl_easy_setopt(curl, CURLOPT_READFUNCTION, ReadCb);
		curl_easy_setopt(curl, CURLOPT_READDATA, &ctx);
		curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, DiscardCb);
		curl_easy_setopt(curl, CURLOPT_USERAGENT, "obs-multistream-dock/1.0");
		curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, 10L);
		CURLcode rc = curl_easy_perform(curl);
		curl_slist_free_all(hdr);
		curl_easy_cleanup(curl);
		if (rc != CURLE_OK && rc != CURLE_ABORTED_BY_CALLBACK && !stop) {
			error = std::string("Upload failed: ") + curl_easy_strerror(rc);
			break;
		}
	}
	return error;
}

} // namespace msd
#endif
