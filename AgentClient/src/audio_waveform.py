"""音频声波峰值后台任务。"""

import agentui


WAVEFORM_BUCKETS = 2048


def _waveform_worker(path, generation, channels, sample_rate, key, is_pcm):
    play_path = ""
    try:
        result = agentui.audio_waveform(path, WAVEFORM_BUCKETS,
                                        channels, sample_rate)
        if result is not None and len(result) >= 4:
            if is_pcm:
                wrapped = agentui.pcm_to_wav(path, channels, sample_rate)
                if wrapped is not None:
                    play_path = str(wrapped)
            return ["audio_wave", generation, path, result, play_path, key]
    except Exception:
        pass
    return ["audio_wave", generation, path, None, "", key]
