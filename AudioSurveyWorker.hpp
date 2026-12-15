#pragma once

#include <condition_variable>
#include <functional>
#include <thread>

struct AudioSurveyJob
{
	uint64_t serial = 0, generation = 0;
	std::wstring phone;
	std::shared_ptr<AudioActivationContext> activation;
};

struct AudioSurveyResult
{
	AudioSurveyJob job;
	AudioSurvey survey;
};

struct PhoneVolumeJob
{
	uint64_t serial = 0, generation = 0;
	std::wstring phone;
	std::shared_ptr<AudioActivationContext> activation;
	PhoneVolumeChange change;
};

struct PhoneVolumeResult
{
	PhoneVolumeJob job;
	PhoneVolumeState state;
};

// Keep Core Audio objects, registrations and COM's MTA alive between samples.
// UI timers enqueue snapshots; callbacks only wake the UI, never run COM work.
class AudioSurveyWorker
{
public:
	using Provider = std::function<AudioSurvey(const std::wstring&, std::shared_ptr<AudioActivationContext>)>;
	using VolumeProvider = std::function<PhoneVolumeState(const std::wstring&, PhoneVolumeChange)>;
	explicit AudioSurveyWorker(HWND window, Provider provider = SurveyPhoneAudio, VolumeProvider volumeProvider = ChangePhoneSessionVolume) :
		window_(window), provider_(std::move(provider)), volumeProvider_(std::move(volumeProvider)), thread_([this] { Run(); }) { }
	~AudioSurveyWorker() { Stop(); }
	void Request(AudioSurveyJob job)
	{
		std::lock_guard<std::mutex> guard(mutex_);
		if (stopping_) return;
		pending_ = std::make_unique<AudioSurveyJob>(std::move(job));
		wake_.notify_one();
	}
	std::unique_ptr<AudioSurveyResult> TakeResult()
	{
		std::lock_guard<std::mutex> guard(mutex_);
		return std::move(result_);
	}
	void RequestVolume(PhoneVolumeJob job)
	{
		std::lock_guard<std::mutex> guard(mutex_);
		if (stopping_) return;
		if (pendingVolume_ && pendingVolume_->activation == job.activation && pendingVolume_->phone == job.phone)
			job.change = MergePhoneVolumeChange(pendingVolume_->change, job.change);
		pendingVolume_ = std::make_unique<PhoneVolumeJob>(std::move(job));
		wake_.notify_one();
	}
	std::unique_ptr<PhoneVolumeResult> TakeVolumeResult()
	{
		std::lock_guard<std::mutex> guard(mutex_);
		return std::move(volumeResult_);
	}
	void Stop()
	{
		{
			std::lock_guard<std::mutex> guard(mutex_);
			stopping_ = true;
			pending_.reset();
			pendingVolume_.reset();
		}
		wake_.notify_one();
		if (thread_.joinable()) thread_.join();
	}
private:
	void Run() noexcept
	{
		const auto initialized = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
		DiagnosticLog(L"audio worker started; persistent MTA thread=" + std::to_wstring(GetCurrentThreadId()) + L" hresult=" + HResultText(initialized));
		for (;;)
		{
			std::unique_ptr<AudioSurveyJob> job;
			std::unique_ptr<PhoneVolumeJob> volumeJob;
			{
				std::unique_lock<std::mutex> lock(mutex_);
				wake_.wait(lock, [this] { return stopping_ || pending_ || pendingVolume_; });
				if (stopping_) break;
				if (pendingVolume_) volumeJob = std::move(pendingVolume_);
				else job = std::move(pending_);
			}
			if (volumeJob)
			{
				auto result = std::make_unique<PhoneVolumeResult>();
				result->job = std::move(*volumeJob);
				if (FAILED(initialized)) result->state.error = initialized;
				else if (!result->job.activation || !result->job.activation->current) result->state.error = E_ABORT;
				else
				{
					try { result->state = volumeProvider_(result->job.phone, result->job.change); }
					catch (const winrt::hresult_error& error) { result->state.error = error.code(); }
					catch (...) { result->state.error = E_FAIL; }
				}
				{
					std::lock_guard<std::mutex> guard(mutex_);
					if (stopping_) break;
					volumeResult_ = std::move(result);
				}
				if (window_) PostMessageW(window_, WM_PHONE_VOLUME_RESULT, 0, 0);
				continue;
			}
			auto result = std::make_unique<AudioSurveyResult>();
			result->job = std::move(*job);
			if (FAILED(initialized)) result->survey.error = initialized;
			else if (!result->job.activation || !result->job.activation->current) result->survey.error = E_ABORT;
			else
			{
				try { result->survey = provider_(result->job.phone, result->job.activation); }
				catch (const winrt::hresult_error& error) { result->survey.error = error.code(); }
				catch (...) { result->survey.error = E_FAIL; }
			}
			{
				std::lock_guard<std::mutex> guard(mutex_);
				if (stopping_) break;
				result_ = std::move(result);
			}
			if (window_) PostMessageW(window_, WM_AUDIO_SURVEY_RESULT, 0, 0);
		}
		if (SUCCEEDED(initialized))
		{
			StopAudioNotifications();
			CoUninitialize();
		}
		DiagnosticLog(L"audio worker stopped; native subscriptions released before MTA shutdown");
	}
	HWND window_;
	Provider provider_;
	VolumeProvider volumeProvider_;
	std::mutex mutex_;
	std::condition_variable wake_;
	bool stopping_ = false;
	std::unique_ptr<AudioSurveyJob> pending_;
	std::unique_ptr<AudioSurveyResult> result_;
	std::unique_ptr<PhoneVolumeJob> pendingVolume_;
	std::unique_ptr<PhoneVolumeResult> volumeResult_;
	std::thread thread_;
};
