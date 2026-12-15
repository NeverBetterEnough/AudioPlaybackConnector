#pragma once

#include <cmath>

struct PhoneVolumeChange
{
	bool setVolume = false;
	float volume = 0;
	bool setMute = false;
	bool muted = false;
};

struct PhoneVolumeState
{
	bool available = false;
	float volume = -1;
	bool muted = false;
	HRESULT error = S_OK;
	unsigned sessions = 0;
};

inline int PhoneVolumePercent(float volume)
{
	if (!std::isfinite(volume)) return 0;
	return static_cast<int>(std::lround((std::clamp)(volume, 0.0f, 1.0f) * 100));
}

inline PhoneVolumeChange MergePhoneVolumeChange(PhoneVolumeChange previous, const PhoneVolumeChange& latest)
{
	if (latest.setVolume) { previous.setVolume = true; previous.volume = latest.volume; }
	if (latest.setMute) { previous.setMute = true; previous.muted = latest.muted; }
	return previous;
}

// Accepts only an audio-session volume interface. Endpoint/master PC volume is
// deliberately outside this path. Raising the slider explicitly unmutes it.
template<typename Volume>
HRESULT ApplySessionVolumeChange(Volume* volume, const PhoneVolumeChange& change)
{
	if (change.setVolume)
	{
		if (!std::isfinite(change.volume)) return E_INVALIDARG;
		const auto result = volume->SetMasterVolume((std::clamp)(change.volume, 0.0f, 1.0f), &PHONE_VOLUME_EVENT);
		if (FAILED(result)) return result;
	}
	if (change.setMute) return volume->SetMute(change.muted, &PHONE_VOLUME_EVENT);
	return change.setVolume ? S_OK : S_FALSE;
}

PhoneVolumeState ChangePhoneSessionVolume(const std::wstring& phone, PhoneVolumeChange change)
{
	PhoneVolumeState result;
	winrt::com_ptr<IMMDeviceEnumerator> enumerator;
	result.error = CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_INPROC_SERVER,
		__uuidof(IMMDeviceEnumerator), enumerator.put_void());
	if (FAILED(result.error)) return result;
	// Match the endpoint used to populate the slider, including paused sessions.
	winrt::com_ptr<IMMDevice> output;
	result.error = enumerator->GetDefaultAudioEndpoint(eRender, eMultimedia, output.put());
	if (FAILED(result.error)) return result;
	std::unordered_set<std::wstring> seen;
	winrt::com_ptr<IAudioSessionManager2> manager;
	result.error = output->Activate(__uuidof(IAudioSessionManager2), CLSCTX_ALL, nullptr, manager.put_void());
	if (FAILED(result.error)) return result;
	winrt::com_ptr<IAudioSessionEnumerator> sessions;
	result.error = manager->GetSessionEnumerator(sessions.put());
	if (FAILED(result.error)) return result;
	int size = 0;
	result.error = sessions->GetCount(&size);
	if (FAILED(result.error)) return result;
	auto controls = AudioDeviceId(output.get()) == g_notificationOutput && phone == g_notificationPhone ?
		NotifiedPhoneSessions(false) :
		std::vector<winrt::com_ptr<IAudioSessionControl>>{};
	for (int j = 0; j < size; ++j)
	{
		winrt::com_ptr<IAudioSessionControl> control;
		if (SUCCEEDED(sessions->GetSession(j, control.put()))) controls.push_back(std::move(control));
	}
	for (const auto& control : controls)
	{
		if (!IsPhoneAudioSession(control.get(), phone)) continue;
		AudioSessionState state = AudioSessionStateExpired;
		if (FAILED(control->GetState(&state)) || state == AudioSessionStateExpired) continue;
		auto control2 = control.try_as<IAudioSessionControl2>();
		wil::unique_cotaskmem_string id;
		if (control2 && SUCCEEDED(control2->GetSessionInstanceIdentifier(id.put())) && id && !seen.insert(id.get()).second) continue;
		auto volume = control.try_as<ISimpleAudioVolume>();
		if (!volume) continue;
		const auto changed = ApplySessionVolumeChange(volume.get(), change);
		if (FAILED(changed)) { result.error = changed; continue; }
		++result.sessions;
		BOOL muted = FALSE;
		auto read = volume->GetMasterVolume(&result.volume);
		if (SUCCEEDED(read)) read = volume->GetMute(&muted);
		if (SUCCEEDED(read))
		{
			result.available = true;
			result.muted = muted != FALSE;
		}
		else result.error = read;
	}
	if (!result.sessions && SUCCEEDED(result.error)) result.error = HRESULT_FROM_WIN32(ERROR_NOT_FOUND);
	return result;
}
