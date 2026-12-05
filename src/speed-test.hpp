// Upload speed test: pushes data over several parallel HTTPS uploads for a few
// seconds and reports the sustained rate. Runs on its own threads.
#pragma once

#include <atomic>
#include <functional>
#include <string>
#include <thread>
#include <vector>

namespace msd {

class SpeedTest {
public:
	// progress(kbpsSoFar, fraction 0..1) and done(kbps, error) are called on a
	// worker thread - marshal to the UI thread yourself.
	using Progress = std::function<void(double kbps, double fraction)>;
	using Done = std::function<void(double kbps, std::string error)>;

	SpeedTest() = default;
	~SpeedTest();

	bool Running() const { return running_; }
	void Start(const std::string &url, Progress progress, Done done, int seconds = 12, int connections = 4);
	void Cancel();

private:
	void Run(std::string url, Progress progress, Done done, int seconds, int connections);

	std::thread thread_;
	std::atomic<bool> running_{false};
	std::atomic<bool> cancel_{false};
};

// Platform upload worker: keeps POSTing to url until `stop` is set, adding
// every byte handed to the network to `sent`. Returns an error string or "".
std::string UploadWorker(const std::string &url, std::atomic<bool> &stop, std::atomic<uint64_t> &sent);

} // namespace msd
