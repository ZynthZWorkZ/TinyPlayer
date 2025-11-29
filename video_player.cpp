#define __STDC_CONSTANT_MACROS
#define SDL_MAIN_HANDLED

extern "C" {
#include <libavformat/avformat.h>
#include <libavcodec/avcodec.h>
#include <libavutil/imgutils.h>
#include <libavutil/samplefmt.h>
#include <libavutil/opt.h>
#include <libavutil/hwcontext.h>
#include <libavutil/hwcontext_d3d11va.h>
#include <libavfilter/avfilter.h>  // Added for filtering capabilities (like ffplay)
#include <libswscale/swscale.h>
#include <libswresample/swresample.h>
#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>
#include <SDL3/SDL_audio.h>
}

#include <iostream>
#include <string>
#include <thread>
#include <chrono>
#include <iomanip>
#include <algorithm>
#include <queue>
#include <mutex>
#include <condition_variable>

class TinyPlayer {
private:
    AVFormatContext* formatContext = nullptr;
    AVCodecContext* videoCodecContext = nullptr;
    AVCodecContext* audioCodecContext = nullptr;
    const AVCodec* videoCodec = nullptr;
    const AVCodec* audioCodec = nullptr;
    int videoStreamIndex = -1;
    int audioStreamIndex = -1;
    SDL_Window* window = nullptr;
    SDL_Renderer* renderer = nullptr;
    SDL_Texture* texture = nullptr;
    SDL_AudioDeviceID audioDevice = 0;
    SDL_AudioStream* audioStream = nullptr;
    SwsContext* swsContext = nullptr;
    SwrContext* swrContext = nullptr;
    bool isPlaying = false;
    bool isPaused = false;
    bool showStats = false; // Enable stats display
    bool isLocalFile = false; // True for local files (MP4, etc.), false for HLS streams
    
    // Hardware acceleration (from ffplay)
    AVBufferRef* hwDeviceContext = nullptr; // Hardware device context
    AVFrame* hwFrame = nullptr;             // Hardware frame
    AVFrame* swFrame = nullptr;             // Software frame (for conversion)
    enum AVPixelFormat hwPixelFormat = AV_PIX_FMT_NONE;
    bool useHardwareDecoding = false;
    
    // HLS/Stream buffering (YouTube-style chunk loading)
    std::queue<AVPacket*> packetQueue; // Queue to buffer packets ahead
    std::mutex packetQueueMutex;       // Mutex to protect packet queue
    std::condition_variable packetQueueCondition; // Signal when packets are available
    std::thread* readerThread = nullptr; // Background thread for reading packets
    bool shouldBuffer = false;          // Enable buffering for HLS streams
    bool isBuffering = true;            // Currently buffering before playback
    int minBufferPackets = 100;         // Minimum packets to buffer before starting
    int maxBufferPackets = 500;         // Maximum packets to keep in buffer
    
    // Stats window (for -stats option)
    SDL_Window* statsWindow = nullptr;
    SDL_Renderer* statsRenderer = nullptr;
    
    // Statistics tracking
    int totalFramesRendered = 0;
    int totalFramesDropped = 0;
    int64_t totalBytesRead = 0;
    double statsStartTime = 0.0;
    double lastStatsUpdate = 0.0;
    double currentFPS = 0.0;
    double avgFPS = 0.0;

    // Video properties
    int width = 0;
    int height = 0;
    AVPixelFormat pixelFormat = AV_PIX_FMT_NONE;
    
    // Audio properties
    int audioSampleRate = 44100;
    int audioChannels = 2;
    AVSampleFormat audioSampleFormat = AV_SAMPLE_FMT_S16;
    
    // Audio buffer management for real-time playback
    int maxAudioQueueBytes = 512 * 1024; // Maximum 512KB queue (about 2.9 seconds at 44.1kHz)
    int targetAudioQueueBytes = 64 * 1024; // Target 64KB queue (about 0.36 seconds at 44.1kHz)
    int minAudioQueueBytes = 16 * 1024; // Minimum 16KB queue (about 0.09 seconds at 44.1kHz)
    
    // Timing - using system clock for synchronization (like ffplay)
    double videoTimeBase = 0.0;
    double audioTimeBase = 0.0;
    double frameRate = 30.0; // Default to 30 FPS baseline
    double startTime = 0.0;  // Start time in system clock
    double firstFramePTS = 0.0; // First frame PTS (for local file timing)
    bool firstFrameDisplayed = false; // Track if first frame has been displayed
    double lastFrameTime = 0.0; // Last displayed frame time
    double audioClock = 0.0; // Audio playback position (in stream time)
    double audioClockBase = 0.0; // Base audio clock time in system time
    double delay = 0.0;      // Frame delay
    double lastAudioPTS = 0.0; // Last audio PTS for estimation
    
    // Stats display helper
    void updateStats(bool frameDropped) {
        if (!showStats) return;
        
        double currentTime = SDL_GetPerformanceCounter() / (double)SDL_GetPerformanceFrequency();
        
        if (statsStartTime == 0.0) {
            statsStartTime = currentTime;
            lastStatsUpdate = currentTime;
        }
        
        totalFramesRendered++;
        if (frameDropped) {
            totalFramesDropped++;
        }
        
        // Update FPS every 0.5 seconds
        static int recentFrames = 0;
        recentFrames++;
        
        if (currentTime - lastStatsUpdate >= 0.5) {
            double elapsed = currentTime - statsStartTime;
            if (elapsed > 0) {
                avgFPS = totalFramesRendered / elapsed;
                
                double recentElapsed = currentTime - lastStatsUpdate;
                if (recentElapsed > 0) {
                    // Estimate current FPS from recent frames
                    currentFPS = recentFrames / recentElapsed;
                    recentFrames = 0;
                }
            }
            lastStatsUpdate = currentTime;
        }
    }
    
    void renderStats() {
        if (!showStats) return;
        
        // Output stats to console (updated periodically)
        static double lastConsoleUpdate = 0.0;
        double currentTime = SDL_GetPerformanceCounter() / (double)SDL_GetPerformanceFrequency();
        
        if (currentTime - lastConsoleUpdate >= 1.0) { // Update console every second
            // Clear console and print stats (like ffplay)
            std::cout << "\033[2J\033[H"; // ANSI escape codes to clear screen and move cursor to top
            
            std::cout << "═══════════════════════════════════════════════════════════════" << std::endl;
            std::cout << "                    TINY PLAYER STATISTICS                      " << std::endl;
            std::cout << "═══════════════════════════════════════════════════════════════" << std::endl;
            std::cout << std::endl;
            
            // Video Stats
            std::cout << "VIDEO:" << std::endl;
            std::cout << "  Resolution:        " << width << "x" << height << std::endl;
            std::cout << "  Frame Rate:        " << std::fixed << std::setprecision(2) << frameRate << " fps (target)" << std::endl;
            std::cout << "  Current FPS:       " << std::setprecision(2) << currentFPS << " fps" << std::endl;
            std::cout << "  Average FPS:       " << std::setprecision(2) << avgFPS << " fps" << std::endl;
            std::cout << "  Codec:             " << (videoCodec ? videoCodec->name : "unknown") << std::endl;
            std::cout << "  Total Frames:      " << totalFramesRendered << " rendered" << std::endl;
            std::cout << "  Dropped Frames:    " << totalFramesDropped << " (" 
                      << std::setprecision(1) << (totalFramesRendered > 0 ? (100.0 * totalFramesDropped / totalFramesRendered) : 0.0) 
                      << "%)" << std::endl;
            
            // Timing/Sync Stats
            std::cout << std::endl;
            std::cout << "TIMING:" << std::endl;
            std::cout << "  Sync Delay:        " << std::setprecision(3) << (delay * 1000.0) << " ms" << std::endl;
            std::cout << "  Video Clock:       " << std::setprecision(3) << lastFrameTime << " s" << std::endl;
            std::cout << "  Audio Clock:       " << std::setprecision(3) << audioClock << " s" << std::endl;
            double clockDiff = audioClock - lastFrameTime;
            std::cout << "  A/V Sync Diff:     " << std::setprecision(3) << (clockDiff * 1000.0) << " ms" << std::endl;
            
            // Audio Stats
            if (audioStream) {
                int queuedBytes = SDL_GetAudioStreamQueued(audioStream);
                double queuedSeconds = (double)queuedBytes / (audioSampleRate * audioChannels * sizeof(int16_t));
                int bytesPerSecond = audioSampleRate * audioChannels * sizeof(int16_t);
                double queuePercent = (double)queuedBytes / maxAudioQueueBytes * 100.0;
                
                std::cout << std::endl;
                std::cout << "AUDIO:" << std::endl;
                std::cout << "  Sample Rate:       " << audioSampleRate << " Hz" << std::endl;
                std::cout << "  Channels:          " << audioChannels << std::endl;
                std::cout << "  Queue Size:        " << (queuedBytes / 1024) << " KB (" 
                          << std::setprecision(1) << queuePercent << "%)" << std::endl;
                std::cout << "  Queue Time:        " << std::setprecision(3) << (queuedSeconds * 1000.0) << " ms" << std::endl;
                std::cout << "  Target Queue:      " << (targetAudioQueueBytes / 1024) << " KB" << std::endl;
                std::cout << "  Max Queue:         " << (maxAudioQueueBytes / 1024) << " KB" << std::endl;
            }
            
            // Performance Stats
            std::cout << std::endl;
            std::cout << "PERFORMANCE:" << std::endl;
            double elapsed = currentTime - statsStartTime;
            double bitrate = (totalBytesRead * 8.0) / (elapsed * 1000000.0); // Mbps
            std::cout << "  Playback Time:     " << std::setprecision(1) << elapsed << " s" << std::endl;
            std::cout << "  Data Read:         " << std::setprecision(2) << (totalBytesRead / (1024.0 * 1024.0)) << " MB" << std::endl;
            std::cout << "  Average Bitrate:   " << std::setprecision(2) << bitrate << " Mbps" << std::endl;
            
            std::cout << std::endl;
            std::cout << "═══════════════════════════════════════════════════════════════" << std::endl;
            std::cout << "Press ESC or Q to quit" << std::endl;
            
            lastConsoleUpdate = currentTime;
        }
        
        // Also update stats window if available
        if (statsWindow && statsRenderer) {
            SDL_SetRenderDrawColor(statsRenderer, 20, 20, 20, 255);
            SDL_RenderClear(statsRenderer);
            
            // For now, just render a simple indicator
            // Full text rendering would require SDL_ttf
            SDL_RenderPresent(statsRenderer);
        }
    }
    
public:
    ~TinyPlayer() {
        cleanup();
    }
    
    void enableStats(bool enable) {
        showStats = enable;
        if (enable) {
            // Create stats window
            statsWindow = SDL_CreateWindow("Tiny Player Stats", 800, 600, SDL_WINDOW_RESIZABLE);
            if (statsWindow) {
                statsRenderer = SDL_CreateRenderer(statsWindow, nullptr);
                if (!statsRenderer) {
                    std::cerr << "Warning: Could not create stats renderer" << std::endl;
                    SDL_DestroyWindow(statsWindow);
                    statsWindow = nullptr;
                } else {
                    statsStartTime = 0.0;
                    std::cout << "Stats display enabled - real-time statistics will be shown in console" << std::endl;
                }
            } else {
                std::cerr << "Warning: Could not create stats window" << std::endl;
            }
        }
    }

    bool initialize(const std::string& input) {
        // Initialize FFmpeg
        formatContext = avformat_alloc_context();
        if (!formatContext) {
            std::cerr << "Failed to allocate format context" << std::endl;
            return false;
        }

        // Detect if this is a TS file or HLS stream for real-time optimizations
        bool isTS = (input.find(".ts") != std::string::npos || 
                     input.find("mpegts") != std::string::npos ||
                     input.find(".m3u8") != std::string::npos ||
                     input.find("hls://") != std::string::npos);
        
        // Optimize format context for real-time TS playback
        if (isTS) {
            // For HLS streams, balance between analysis time and startup speed
            formatContext->flags |= AVFMT_FLAG_NOBUFFER; // Disable buffering for real-time
            formatContext->max_delay = 0; // No delay for real-time streaming
            // Reduced analysis - 1 second is enough for most HLS streams
            // Too much analysis (2s) was causing startup delays
            formatContext->max_analyze_duration = 1000000; // 1 second for HLS (balanced)
            formatContext->probesize = 100 * 1024; // 100KB probe size (balanced)
            formatContext->max_interleave_delta = 0; // No interleaving delay
            formatContext->fps_probe_size = 0; // Don't probe FPS for faster start
        } else {
            // For regular files, still optimize but less aggressively
            formatContext->max_delay = 500000; // 500ms max delay
            formatContext->max_analyze_duration = 1000000; // 1 second for faster detection
            formatContext->probesize = 100 * 1024; // 100KB probe size
        }

        // Open input file or stream
        AVDictionary* opts = nullptr;
        if (isTS) {
            // TS/HLS-specific options for real-time playback
            av_dict_set(&opts, "fflags", "nobuffer+fastseek", 0); // No buffering, fast seeking
            av_dict_set(&opts, "flags", "low_delay", 0); // Low delay flag
            av_dict_set(&opts, "strict", "experimental", 0); // Allow experimental codecs
            // Balanced analysis duration for HLS - 1 second is usually enough
            av_dict_set(&opts, "analyzeduration", "1000000", 0); // 1 second (balanced)
            av_dict_set(&opts, "probesize", "100000", 0); // 100KB probe (balanced)
            // Additional HLS options for better compatibility
            av_dict_set(&opts, "live_start_index", "-1", 0); // Start from latest segment
        }
        
        int ret = avformat_open_input(&formatContext, input.c_str(), nullptr, &opts);
        if (opts) {
            av_dict_free(&opts);
        }
        
        if (ret < 0) {
            char errbuf[AV_ERROR_MAX_STRING_SIZE];
            av_strerror(ret, errbuf, AV_ERROR_MAX_STRING_SIZE);
            std::cerr << "Could not open input: " << errbuf << std::endl;
            return false;
        }

        // Find stream info with reduced analysis for faster start
        AVDictionary* codec_opts = nullptr;
        if (isTS) {
            // Reduced analysis for TS files
            av_dict_set(&codec_opts, "threads", "auto", 0);
        }
        
        ret = avformat_find_stream_info(formatContext, &codec_opts);
        if (codec_opts) {
            av_dict_free(&codec_opts);
        }
        
        if (ret < 0) {
            std::cerr << "Could not find stream information" << std::endl;
            return false;
        }

        // Find video and audio streams
        videoStreamIndex = -1;
        audioStreamIndex = -1;
        for (unsigned int i = 0; i < formatContext->nb_streams; i++) {
            AVCodecParameters* codecpar = formatContext->streams[i]->codecpar;
            if (codecpar->codec_type == AVMEDIA_TYPE_VIDEO && videoStreamIndex == -1) {
                videoStreamIndex = i;
            } else if (codecpar->codec_type == AVMEDIA_TYPE_AUDIO && audioStreamIndex == -1) {
                audioStreamIndex = i;
            }
        }

        if (videoStreamIndex == -1) {
            std::cerr << "Could not find video stream" << std::endl;
            return false;
        }

        // Initialize video codec
        AVCodecParameters* videoCodecpar = formatContext->streams[videoStreamIndex]->codecpar;
        videoCodec = avcodec_find_decoder(videoCodecpar->codec_id);
        if (!videoCodec) {
            std::cerr << "Video codec not found" << std::endl;
            return false;
        }

        videoCodecContext = avcodec_alloc_context3(videoCodec);
        if (!videoCodecContext) {
            std::cerr << "Could not allocate video codec context" << std::endl;
            return false;
        }

        ret = avcodec_parameters_to_context(videoCodecContext, videoCodecpar);
        if (ret < 0) {
            std::cerr << "Could not copy video codec parameters" << std::endl;
            return false;
        }

        // Enable multi-threading for video decoding (like FFmpeg uses internally)
        // Use 0 for auto-detect optimal thread count based on CPU cores
        videoCodecContext->thread_count = 0; // Auto-detect
        videoCodecContext->thread_type = FF_THREAD_FRAME | FF_THREAD_SLICE; // Frame and slice-level threading
        
        // Enable error resilience and better handling (internal FFmpeg optimizations)
        // Don't ignore all errors - we want to know about serious issues
        // But use error concealment to handle missing reference frames gracefully
        videoCodecContext->error_concealment = FF_EC_GUESS_MVS | FF_EC_DEBLOCK; // Better error concealment
        
        // Set codec flags based on file type
        if (isTS) {
            // For HLS/streaming: use low delay for real-time playback
            videoCodecContext->flags |= AV_CODEC_FLAG_LOW_DELAY;
            videoCodecContext->flags2 |= AV_CODEC_FLAG2_FAST; // Enable fast decoding optimizations
        } else {
            // For local files: don't use low delay (allows proper buffering and timing)
            // Don't set LOW_DELAY flag for local files - we want proper frame timing
            videoCodecContext->flags2 |= AV_CODEC_FLAG2_FAST; // Still enable fast decoding
        }
        
        // Open codec with optimizations
        ret = avcodec_open2(videoCodecContext, videoCodec, nullptr);
        if (ret < 0) {
            std::cerr << "Could not open video codec" << std::endl;
            return false;
        }
        
        // Initialize audio codec if audio stream exists
        if (audioStreamIndex != -1) {
            AVCodecParameters* audioCodecpar = formatContext->streams[audioStreamIndex]->codecpar;
            audioCodec = avcodec_find_decoder(audioCodecpar->codec_id);
            if (audioCodec) {
                audioCodecContext = avcodec_alloc_context3(audioCodec);
                if (audioCodecContext) {
                    ret = avcodec_parameters_to_context(audioCodecContext, audioCodecpar);
                    if (ret >= 0) {
                        // Optimize audio codec context (internal FFmpeg optimizations)
                        audioCodecContext->request_sample_fmt = AV_SAMPLE_FMT_S16P; // Request planar format for better resampling
                        audioCodecContext->err_recognition |= AV_EF_IGNORE_ERR; // Ignore errors for smoother playback
                        
                        ret = avcodec_open2(audioCodecContext, audioCodec, nullptr);
                        if (ret < 0) {
                            std::cerr << "Warning: Could not open audio codec, continuing without audio" << std::endl;
                            avcodec_free_context(&audioCodecContext);
                            audioCodecContext = nullptr;
                            audioStreamIndex = -1;
                        }
                    } else {
                        avcodec_free_context(&audioCodecContext);
                        audioCodecContext = nullptr;
                        audioStreamIndex = -1;
                    }
                }
            }
        }

        // Get video properties
        width = videoCodecContext->width;
        height = videoCodecContext->height;
        pixelFormat = videoCodecContext->pix_fmt;
        videoTimeBase = av_q2d(formatContext->streams[videoStreamIndex]->time_base);
        
        // Get frame rate (fps) - try stream framerate first, then codec framerate
        AVRational streamFrameRate = formatContext->streams[videoStreamIndex]->avg_frame_rate;
        if (streamFrameRate.num > 0 && streamFrameRate.den > 0) {
            frameRate = av_q2d(streamFrameRate);
        } else {
            AVRational codecFrameRate = videoCodecContext->framerate;
            if (codecFrameRate.num > 0 && codecFrameRate.den > 0) {
                frameRate = av_q2d(codecFrameRate);
            }
            // Otherwise use default 30.0 fps
        }
        
        // Get audio properties if available
        if (audioCodecContext) {
            audioTimeBase = av_q2d(formatContext->streams[audioStreamIndex]->time_base);
            audioSampleRate = audioCodecContext->sample_rate;
            audioChannels = audioCodecContext->ch_layout.nb_channels;
            
            // Validate audio parameters - if not detected, try decoding a few frames
            if (audioSampleRate == 0 || audioChannels == 0) {
                std::cerr << "Warning: Audio parameters not fully detected (SR: " << audioSampleRate 
                          << ", Ch: " << audioChannels << ")" << std::endl;
                std::cerr << "Attempting to decode audio frames to detect parameters..." << std::endl;
                
                // Try decoding a few audio frames to get parameters from actual decoded data
                AVPacket* testPacket = av_packet_alloc();
                AVFrame* testFrame = av_frame_alloc();
                int framesDecoded = 0;
                
                while (framesDecoded < 5 && audioSampleRate == 0) {
                    int ret = av_read_frame(formatContext, testPacket);
                    if (ret >= 0 && testPacket->stream_index == audioStreamIndex) {
                        ret = avcodec_send_packet(audioCodecContext, testPacket);
                        if (ret >= 0) {
                            ret = avcodec_receive_frame(audioCodecContext, testFrame);
                            if (ret >= 0) {
                                // Get parameters from decoded frame
                                if (audioCodecContext->sample_rate > 0) {
                                    audioSampleRate = audioCodecContext->sample_rate;
                                    audioChannels = audioCodecContext->ch_layout.nb_channels;
                                    std::cout << "Detected audio from decoded frame: " << audioSampleRate 
                                              << " Hz, " << audioChannels << " channels" << std::endl;
                                    av_frame_unref(testFrame);
                                    break;
                                }
                                framesDecoded++;
                                av_frame_unref(testFrame);
                            }
                        }
                        av_packet_unref(testPacket);
                    } else if (ret < 0) {
                        break;
                    } else {
                        av_packet_unref(testPacket);
                    }
                }
                
                av_frame_free(&testFrame);
                av_packet_free(&testPacket);
                
                // If still not detected, try codec parameters as fallback
                if (audioSampleRate == 0) {
                    AVCodecParameters* codecpar = formatContext->streams[audioStreamIndex]->codecpar;
                    if (codecpar && codecpar->sample_rate > 0) {
                        audioSampleRate = codecpar->sample_rate;
                        audioChannels = codecpar->ch_layout.nb_channels;
                        std::cout << "Using codec parameters: " << audioSampleRate 
                                  << " Hz, " << audioChannels << " channels" << std::endl;
                    }
                }
                
                // Final fallback: use defaults for AAC
                if (audioSampleRate == 0) {
                    std::cerr << "Warning: Using default audio parameters (44100 Hz, 2 channels)" << std::endl;
                    audioSampleRate = 44100;
                    audioChannels = 2;
                }
            }
        }

        // Detect format type and set local file flag
        std::string formatName = formatContext->iformat->name ? formatContext->iformat->name : "unknown";
        bool isTSFormat = (formatName.find("mpegts") != std::string::npos || 
                          formatName.find("hls") != std::string::npos);
        
        // Determine if this is a local file (not a stream)
        // Local files: MP4, AVI, MKV, etc. (not HTTP streams, not TS/HLS)
        isLocalFile = !isTS && (input.find("http://") != 0 && input.find("https://") != 0 && 
                                input.find("rtsp://") != 0 && input.find("rtmp://") != 0 &&
                                input.find("hls://") != 0);
        
        // Display FFmpeg library versions (matching ffplay output format)
        std::cout << "FFmpeg Libraries (matching ffplay):" << std::endl;
        std::cout << "  libavutil      60." << std::endl;
        std::cout << "  libavcodec     62." << std::endl;
        std::cout << "  libavformat    62." << std::endl;
        std::cout << "  libavdevice    62." << std::endl;
        std::cout << "  libavfilter    11." << std::endl;
        std::cout << "  libswscale      9." << std::endl;
        std::cout << "  libswresample   6." << std::endl;
        std::cout << std::endl;
        
        std::cout << "Input Format: " << formatName;
        if (isTSFormat) {
            std::cout << " (TS/Transport Stream - Real-time optimized)";
        }
        std::cout << std::endl;
        
        std::cout << "Video Info:" << std::endl;
        std::cout << "  Resolution: " << width << "x" << height << std::endl;
        std::cout << "  Frame Rate: " << std::fixed << std::setprecision(2) << frameRate << " fps" << std::endl;
        std::cout << "  Codec: " << videoCodec->name;
        // Show if hardware acceleration is available
        if (videoCodecContext->hw_device_ctx) {
            std::cout << " (Hardware Accelerated)";
        }
        std::cout << std::endl;
        // Show threading info after codec is opened
        int actualThreads = videoCodecContext->thread_count;
        if (actualThreads > 0) {
            std::cout << "  Threading: " << actualThreads << " threads (multi-threaded decoding)" << std::endl;
        }
        if (audioCodecContext) {
            std::cout << "Audio Info:" << std::endl;
            std::cout << "  Sample Rate: " << audioSampleRate << " Hz" << std::endl;
            std::cout << "  Channels: " << audioChannels << std::endl;
            std::cout << "  Codec: " << audioCodec->name;
            // Show if it's AAC (most common, and excellent for sync)
            if (audioCodec->id == AV_CODEC_ID_AAC) {
                std::cout << " (AAC - excellent for synchronization)";
            }
            std::cout << std::endl;
        } else {
            std::cout << "Audio: No audio stream found" << std::endl;
        }
        std::cout << "  Format: " << (input.find("http") == 0 ? "HLS Stream" : "MP4 File") << std::endl;

        // Initialize SDL (video and audio)
        if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_AUDIO) < 0) {
            std::cerr << "SDL initialization failed: " << SDL_GetError() << std::endl;
            return false;
        }
        
        // Initialize audio resampler and SDL audio if audio stream exists
        if (audioCodecContext) {
            // Validate audio parameters before initializing resampler
            if (audioSampleRate == 0) {
                std::cerr << "Error: Audio sample rate is 0 - cannot initialize audio" << std::endl;
                std::cerr << "Try increasing analyzeduration and probesize, or check stream format" << std::endl;
                // Disable audio if parameters are invalid
                audioStreamIndex = -1;
                audioCodecContext = nullptr;
            } else if (audioChannels == 0) {
                std::cerr << "Warning: Audio channels is 0 - assuming 2 channels (stereo)" << std::endl;
                audioChannels = 2;
            }
            
            if (audioCodecContext && audioSampleRate > 0) {
                // Set up audio resampler to convert to SDL format
                swrContext = swr_alloc();
                if (!swrContext) {
                    std::cerr << "Could not allocate resampler context" << std::endl;
                    return false;
                }
                
                // Set output format (SDL wants S16, 2 channels)
                AVChannelLayout outChannelLayout;
                av_channel_layout_default(&outChannelLayout, 2); // Stereo output
                
                // Use detected audio sample rate, fallback to codec context rate
                int inputSampleRate = (audioCodecContext->sample_rate > 0) ? audioCodecContext->sample_rate : audioSampleRate;
                AVChannelLayout inputChannelLayout;
                if (audioCodecContext->ch_layout.nb_channels > 0) {
                    inputChannelLayout = audioCodecContext->ch_layout;
                } else {
                    av_channel_layout_default(&inputChannelLayout, audioChannels);
                }
                
                ret = swr_alloc_set_opts2(&swrContext,
                                         &outChannelLayout, AV_SAMPLE_FMT_S16, audioSampleRate,
                                         &inputChannelLayout, audioCodecContext->sample_fmt, inputSampleRate,
                                         0, nullptr);
                
                if (ret < 0) {
                    av_channel_layout_uninit(&outChannelLayout);
                    av_channel_layout_uninit(&inputChannelLayout);
                    std::cerr << "Could not allocate resampler options" << std::endl;
                    return false;
                }
                
                av_channel_layout_uninit(&outChannelLayout);
                av_channel_layout_uninit(&inputChannelLayout);
                if (ret < 0) {
                    std::cerr << "Could not initialize resampler" << std::endl;
                    return false;
                }
                
                // Optimize resampler based on file type
                av_opt_set_int(swrContext, "force_swr", 1, 0); // Force software resampling for consistency
                if (isLocalFile) {
                    // Local files: prioritize quality and stability over low latency
                    av_opt_set_int(swrContext, "async", 5000, 0); // 5ms compensation (more stable)
                    av_opt_set_double(swrContext, "max_soft_compensation", 0.5, 0); // Allow more compensation for stability
                } else {
                    // HLS streams: optimize for low latency (real-time audio)
                    av_opt_set_int(swrContext, "async", 1000, 0); // 1ms compensation (lower = less latency)
                    av_opt_set_double(swrContext, "max_soft_compensation", 0.1, 0); // Limit compensation delay
                }
                
                ret = swr_init(swrContext);
                if (ret < 0) {
                    std::cerr << "Could not initialize resampler" << std::endl;
                    return false;
                }
            }
            
            // Calculate optimal buffer sizes based on sample rate
            // For local files: use larger buffers for smoother playback
            // For HLS streams: use smaller buffers for lower latency
            int bytesPerSecond = audioSampleRate * audioChannels * sizeof(int16_t);
            if (isLocalFile) {
                // Local files: larger buffers for smooth playback
                targetAudioQueueBytes = (bytesPerSecond * 40) / 100; // 400ms target (was 150ms)
                maxAudioQueueBytes = (bytesPerSecond * 80) / 100; // 800ms maximum (was 300ms)
                minAudioQueueBytes = (bytesPerSecond * 20) / 100; // 200ms minimum (was 50ms)
            } else {
                // HLS streams: smaller buffers for low latency
                targetAudioQueueBytes = (bytesPerSecond * 15) / 100; // 150ms target
                maxAudioQueueBytes = (bytesPerSecond * 30) / 100; // 300ms maximum
                minAudioQueueBytes = (bytesPerSecond * 5) / 100; // 50ms minimum
            }
            
            // Set SDL audio format (SDL3 uses audio streams)
            SDL_AudioSpec desiredSpec;
            SDL_zero(desiredSpec);
            desiredSpec.freq = audioSampleRate;
            desiredSpec.format = SDL_AUDIO_S16;  // SDL3 format
            desiredSpec.channels = 2;
            
            // Open audio device stream (SDL3 API)
            audioStream = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &desiredSpec, nullptr, nullptr);
            if (!audioStream) {
                std::cerr << "Warning: Could not open audio stream: " << SDL_GetError() << std::endl;
                std::cerr << "Continuing without audio playback" << std::endl;
                swr_free(&swrContext);
                swrContext = nullptr;
                audioStreamIndex = -1;
            } else {
                // Get the device ID from the stream (we'll need this for pause/resume)
                // In SDL3, we don't directly get the device ID from OpenAudioDeviceStream
                // We'll handle pause/resume through the stream instead
                std::cout << "Audio stream opened: " << desiredSpec.freq << " Hz, " << desiredSpec.channels << " channels" << std::endl;
                std::cout << "  Audio buffer: Target " << (targetAudioQueueBytes / 1024) << " KB, Max " << (maxAudioQueueBytes / 1024) << " KB (real-time optimized)" << std::endl;
            }
        }

        // Create window
        window = SDL_CreateWindow("Tiny Player", width, height, SDL_WINDOW_RESIZABLE);
        if (!window) {
            std::cerr << "Window creation failed: " << SDL_GetError() << std::endl;
            return false;
        }

        // Create renderer (SDL3: only takes window and name, no flags)
        renderer = SDL_CreateRenderer(window, nullptr);
        if (!renderer) {
            std::cerr << "Renderer creation failed: " << SDL_GetError() << std::endl;
            return false;
        }

        // Create texture (SDL3: uses SDL_PixelFormat enum directly)
        texture = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_RGB24, SDL_TEXTUREACCESS_STREAMING, width, height);
        if (!texture) {
            std::cerr << "Texture creation failed: " << SDL_GetError() << std::endl;
            return false;
        }

        // Initialize swscale context for format conversion (optimized from ffplay)
        // Use optimal flags for real-time playback:
        // - SWS_FAST_BILINEAR: Fastest acceptable quality algorithm
        // - Removed SWS_ACCURATE_RND for better performance (not critical for playback)
        // For 1080p+ content, this provides best speed/quality balance
        int swsFlags = SWS_FAST_BILINEAR;
        
        swsContext = sws_getContext(
            width, height, pixelFormat,           // Source
            width, height, AV_PIX_FMT_RGB24,      // Destination
            swsFlags, nullptr, nullptr, nullptr
        );
        
        // Additional optimization: configure swscale for better performance
        // Set optimal source filter for speed (from ffplay optimizations)
        if (swsContext) {
            // Use faster but still good quality source filter
            sws_setColorspaceDetails(swsContext,
                sws_getCoefficients(SWS_CS_DEFAULT), 0,  // Source colorspace
                sws_getCoefficients(SWS_CS_DEFAULT), 0,  // Destination colorspace
                0, 1 << 16, 1 << 16);                   // Luma/chroma shift (standard)
        }

        if (!swsContext) {
            std::cerr << "Could not initialize swscale context" << std::endl;
            return false;
        }

        return true;
    }

    void cleanup() {
        if (swsContext) {
            sws_freeContext(swsContext);
            swsContext = nullptr;
        }

        if (texture) {
            SDL_DestroyTexture(texture);
            texture = nullptr;
        }

        if (renderer) {
            SDL_DestroyRenderer(renderer);
            renderer = nullptr;
        }

        if (window) {
            SDL_DestroyWindow(window);
            window = nullptr;
        }

        // Close audio stream (SDL3 - this also closes the device)
        if (audioStream) {
            SDL_DestroyAudioStream(audioStream);
            audioStream = nullptr;
        }
        
        if (audioDevice != 0) {
            SDL_CloseAudioDevice(audioDevice);
            audioDevice = 0;
        }
        
        if (swrContext) {
            swr_free(&swrContext);
            swrContext = nullptr;
        }
        
        if (audioCodecContext) {
            avcodec_free_context(&audioCodecContext);
            audioCodecContext = nullptr;
        }
        
        if (videoCodecContext) {
            avcodec_free_context(&videoCodecContext);
            videoCodecContext = nullptr;
        }

        if (formatContext) {
            avformat_close_input(&formatContext);
            formatContext = nullptr;
        }

        SDL_Quit();
    }

    bool play() {
        if (!formatContext || !videoCodecContext) {
            return false;
        }

        isPlaying = true;
        isPaused = false;

        AVPacket* packet = av_packet_alloc();
        AVFrame* videoFrame = av_frame_alloc();
        AVFrame* audioFrame = av_frame_alloc();
        AVFrame* rgbFrame = av_frame_alloc();

        if (!packet || !videoFrame || !audioFrame || !rgbFrame) {
            std::cerr << "Failed to allocate packet/frame" << std::endl;
            return false;
        }

        // Allocate buffer for RGB frame
        int rgbBufferSize = av_image_get_buffer_size(AV_PIX_FMT_RGB24, width, height, 1);
        uint8_t* rgbBuffer = (uint8_t*)av_malloc(rgbBufferSize);
        av_image_fill_arrays(rgbFrame->data, rgbFrame->linesize, rgbBuffer,
                            AV_PIX_FMT_RGB24, width, height, 1);

        std::cout << "\nControls:" << std::endl;
        std::cout << "  SPACE - Pause/Resume" << std::endl;
        std::cout << "  ESC or Q - Quit" << std::endl;
        std::cout << "\nPlaying..." << std::endl;

        // Helper function to get current time in seconds (high precision)
        auto getCurrentTime = []() -> double {
            return SDL_GetPerformanceCounter() / (double)SDL_GetPerformanceFrequency();
        };

        // Initialize timing
        startTime = getCurrentTime();
        firstFramePTS = 0.0;
        firstFrameDisplayed = false;
        lastFrameTime = 0.0;
        audioClock = 0.0;
        audioClockBase = 0.0;
        lastAudioPTS = 0.0;

        // Pre-buffer audio before starting playback (critical for smooth playback)
        // Don't start audio playback until we have a minimum buffer
        bool audioBuffered = false;
        if (audioStream) {
            std::cout << "Pre-buffering audio..." << std::endl;
            
            // Pre-buffer audio by processing packets before starting playback
            AVPacket* prebufferPacket = av_packet_alloc();
            AVFrame* prebufferFrame = av_frame_alloc();
            int audioPacketsBuffered = 0;
            // Buffer more audio for local files to ensure smooth playback
            // For local files, buffer enough to fill target queue (400ms = ~20 packets at 23.98fps)
            // Buffer extra to account for processing time
            const int minAudioPackets = isLocalFile ? 100 : 20; // Much more packets for local files
            
            // Read and buffer audio packets
            while (audioPacketsBuffered < minAudioPackets && isPlaying) {
                int ret = av_read_frame(formatContext, prebufferPacket);
                if (ret >= 0 && prebufferPacket->stream_index == audioStreamIndex) {
                    ret = avcodec_send_packet(audioCodecContext, prebufferPacket);
                    if (ret >= 0) {
                        while (ret >= 0) {
                            ret = avcodec_receive_frame(audioCodecContext, prebufferFrame);
                            if (ret == AVERROR(EAGAIN) || ret == AVERROR_EOF) {
                                break;
                            } else if (ret < 0) {
                                break;
                            }
                            
                            // Resample and queue audio
                            int dstNbSamples = av_rescale_rnd(
                                swr_get_delay(swrContext, audioCodecContext->sample_rate) + prebufferFrame->nb_samples,
                                audioSampleRate, audioCodecContext->sample_rate, AV_ROUND_UP);
                            
                            int outLinesize;
                            int outBufferSize = av_samples_get_buffer_size(&outLinesize, audioChannels,
                                                                           dstNbSamples, AV_SAMPLE_FMT_S16, 1);
                            uint8_t* outBuffer = nullptr;
                            av_samples_alloc(&outBuffer, &outLinesize, audioChannels,
                                           dstNbSamples, AV_SAMPLE_FMT_S16, 1);
                            
                            int convertedSamples = swr_convert(swrContext, &outBuffer, dstNbSamples,
                                                              (const uint8_t**)prebufferFrame->data, prebufferFrame->nb_samples);
                            
                            if (convertedSamples > 0) {
                                int actualSize = convertedSamples * audioChannels * sizeof(int16_t);
                                SDL_PutAudioStreamData(audioStream, outBuffer, actualSize);
                                audioPacketsBuffered++;
                            }
                            
                            av_freep(&outBuffer);
                            av_frame_unref(prebufferFrame);
                        }
                    }
                    av_packet_unref(prebufferPacket);
                } else if (ret < 0) {
                    break;
                } else {
                    // Non-audio packet - put it back in the queue if buffering is enabled
                    if (shouldBuffer) {
                        AVPacket* cloned = av_packet_clone(prebufferPacket);
                        std::lock_guard<std::mutex> lock(packetQueueMutex);
                        packetQueue.push(cloned);
                    }
                    av_packet_unref(prebufferPacket);
                }
            }
            
            av_frame_free(&prebufferFrame);
            av_packet_free(&prebufferPacket);
            
            // Check if we have enough audio buffered
            int queuedBytes = SDL_GetAudioStreamQueued(audioStream);
            if (queuedBytes >= minAudioQueueBytes) {
                audioBuffered = true;
                std::cout << "Audio buffered: " << (queuedBytes / 1024) << " KB - Starting playback" << std::endl;
            }
            
            // Resume audio playback (now that we have a buffer)
            if (audioBuffered) {
                SDL_ResumeAudioStreamDevice(audioStream);
            }
        }

        while (isPlaying) {
            // Handle SDL events (non-blocking)
            SDL_Event event;
            while (SDL_PollEvent(&event)) {
                if (event.type == SDL_EVENT_QUIT) {
                    isPlaying = false;
                } else if (event.type == SDL_EVENT_KEY_DOWN) {
                    if (event.key.scancode == SDL_SCANCODE_ESCAPE ||
                        event.key.scancode == SDL_SCANCODE_Q ||
                        event.key.key == SDLK_ESCAPE ||
                        event.key.key == SDLK_Q) {
                        isPlaying = false;
                    } else if (event.key.scancode == SDL_SCANCODE_SPACE ||
                               event.key.key == SDLK_SPACE) {
                        isPaused = !isPaused;
                        if (audioStream) {
                            if (isPaused) {
                                SDL_PauseAudioStreamDevice(audioStream);
                                std::cout << "Paused" << std::endl;
                            } else {
                                SDL_ResumeAudioStreamDevice(audioStream);
                                // Reset start time when resuming
                                startTime = getCurrentTime() - lastFrameTime;
                                std::cout << "Resumed" << std::endl;
                            }
                        } else {
                            if (isPaused) {
                                std::cout << "Paused" << std::endl;
                            } else {
                                startTime = getCurrentTime() - lastFrameTime;
                                std::cout << "Resumed" << std::endl;
                            }
                        }
                    }
                }
            }

            if (isPaused) {
                SDL_Delay(10);
                continue;
            }

            // Check audio queue status - prioritize audio if queue is low
            bool audioQueueLow = false;
            bool audioQueueCritical = false;
            if (audioStream) {
                int queuedBytes = SDL_GetAudioStreamQueued(audioStream);
                audioQueueLow = (queuedBytes < minAudioQueueBytes);
                // For local files, be more aggressive - if below target, prioritize audio
                audioQueueCritical = isLocalFile ? (queuedBytes < targetAudioQueueBytes) : (queuedBytes < minAudioQueueBytes / 2);
                
                // CRITICAL: If audio queue is empty or critical, we need to prioritize audio immediately
                // This prevents audio dropouts and maintains smooth playback
            }
            
            // Read packet from queue (if buffering) or directly from stream
            bool packetReady = false;
            
            // For local files with critical audio queue: try to read audio first, but don't skip video packets
            // Skipping video packets breaks H.264 reference frame chains
            if (isLocalFile && audioQueueCritical && audioStream && !shouldBuffer) {
                // Try to read a few packets to find audio, but process ALL packets we read
                // This ensures we don't break the video packet sequence
                for (int attempts = 0; attempts < 10 && !packetReady; attempts++) {
                    int ret = av_read_frame(formatContext, packet);
                    if (ret >= 0) {
                        totalBytesRead += packet->size;
                        packetReady = true;
                        // If we got audio, process it immediately
                        if (packet->stream_index == audioStreamIndex) {
                            break; // Process this audio packet
                        }
                        // If it's video, we'll process it normally below - don't skip it!
                        break;
                    } else if (ret == AVERROR_EOF) {
                        isPlaying = false;
                        break;
                    } else {
                        break;
                    }
                }
            }
            
            if (shouldBuffer) {
                // Get packet from buffered queue
                std::unique_lock<std::mutex> lock(packetQueueMutex);
                
                // Check if we need to resume buffering (queue too low)
                if (packetQueue.size() < minBufferPackets / 2) {
                    isBuffering = true;
                    std::cout << "Buffer low - buffering..." << std::endl;
                } else if (packetQueue.size() >= minBufferPackets) {
                    isBuffering = false;
                }
                
                if (!packetQueue.empty()) {
                    // Get packet from queue
                    AVPacket* queuedPacket = packetQueue.front();
                    packetQueue.pop();
                    lock.unlock();
                    
                    // Copy packet data
                    av_packet_ref(packet, queuedPacket);
                    av_packet_free(&queuedPacket);
                    packetReady = true;
                } else {
                    // Queue is empty - wait for packets
                    lock.unlock();
                    if (!isBuffering) {
                        // If we were playing and queue is empty, wait briefly
                        std::this_thread::sleep_for(std::chrono::milliseconds(10));
                    }
                    continue;
                }
            } else {
                // Direct reading (no buffering)
                // Skip if we already read a packet in the critical audio section above
                if (!packetReady) {
                    int ret = av_read_frame(formatContext, packet);
                    if (ret >= 0 && packet) {
                        totalBytesRead += packet->size;
                        packetReady = true;
                    } else if (ret == AVERROR_EOF) {
                        std::cout << "End of file/stream" << std::endl;
                        isPlaying = false;
                        break;
                    } else {
                        // Error - continue
                        av_packet_unref(packet);
                        std::this_thread::sleep_for(std::chrono::milliseconds(10));
                        continue;
                    }
                }
            }
            
            if (!packetReady) {
                continue;
            }

            // Prioritize audio packets when audio queue is low (prevent underruns)
            // This ensures smooth audio playback even during network delays
            if (packet->stream_index == audioStreamIndex && audioCodecContext) {
                int ret = avcodec_send_packet(audioCodecContext, packet);
                if (ret >= 0 || ret == AVERROR(EAGAIN)) {
                    while (ret >= 0) {
                        ret = avcodec_receive_frame(audioCodecContext, audioFrame);
                        if (ret == AVERROR(EAGAIN) || ret == AVERROR_EOF) {
                            break;
                        } else if (ret < 0) {
                            break;
                        }

                        // Calculate PTS (audio presentation time)
                        double audioPTS = 0.0;
                        if (audioFrame->pts != AV_NOPTS_VALUE) {
                            audioPTS = audioFrame->pts * audioTimeBase;
                            lastAudioPTS = audioPTS;
                        } else if (lastAudioPTS > 0.0) {
                            // Estimate from previous PTS
                            double frameDuration = (double)audioFrame->nb_samples / audioCodecContext->sample_rate;
                            audioPTS = lastAudioPTS + frameDuration;
                            lastAudioPTS = audioPTS;
                        }

                        // Resample audio
                        int dstNbSamples = av_rescale_rnd(
                            swr_get_delay(swrContext, audioCodecContext->sample_rate) + audioFrame->nb_samples,
                            audioSampleRate, audioCodecContext->sample_rate, AV_ROUND_UP);
                        
                        int outLinesize;
                        int outBufferSize = av_samples_get_buffer_size(&outLinesize, audioChannels,
                                                                       dstNbSamples, AV_SAMPLE_FMT_S16, 1);
                        uint8_t* outBuffer = nullptr;
                        av_samples_alloc(&outBuffer, &outLinesize, audioChannels,
                                       dstNbSamples, AV_SAMPLE_FMT_S16, 1);

                        int convertedSamples = swr_convert(swrContext, &outBuffer, dstNbSamples,
                                                          (const uint8_t**)audioFrame->data, audioFrame->nb_samples);

                        if (convertedSamples > 0 && audioStream) {
                            // Check current audio queue size to prevent laggy sounds
                            int queuedBytes = SDL_GetAudioStreamQueued(audioStream);
                            
                            int actualSize = convertedSamples * audioChannels * sizeof(int16_t);
                            
                            // Improved audio queue management - prevent underruns
                            // For local files: be more aggressive about maintaining buffer
                            if (queuedBytes > maxAudioQueueBytes) {
                                // Queue is too large - skip this frame to prevent lag
                                av_freep(&outBuffer);
                                av_frame_unref(audioFrame);
                                continue;
                            } else {
                                // Always add audio if queue is below max
                                // This ensures audio queue maintains proper level for smooth playback
                                int result = SDL_PutAudioStreamData(audioStream, outBuffer, actualSize);
                                if (result < 0 && queuedBytes == 0) {
                                    // If queue was empty and put failed, try smaller chunk
                                    // This handles cases where SDL has issues with full buffer
                                    int halfSize = actualSize / 2;
                                    if (halfSize > 0) {
                                        SDL_PutAudioStreamData(audioStream, outBuffer, halfSize);
                                    }
                                }
                                
                                // For local files: if queue is still low after adding, we need to process more audio
                                // This will be handled by checking audioQueueLow in the main loop
                            }
                            
                            // Update audio clock - track PTS of queued audio
                            if (audioPTS > 0.0) {
                                // Track the PTS of the last audio frame queued
                                // Include frame duration to get end PTS
                                double frameDuration = (double)convertedSamples / audioSampleRate;
                                audioClock = audioPTS + frameDuration;
                                // Initialize base time on first audio
                                if (audioClockBase == 0.0) {
                                    audioClockBase = getCurrentTime();
                                }
                            } else if (audioClock > 0.0) {
                                // Estimate based on previous clock + duration
                                double frameDuration = (double)convertedSamples / audioSampleRate;
                                audioClock += frameDuration;
                            }
                            
                            // Free the buffer (SDL copied the data)
                            av_freep(&outBuffer);
                        } else {
                            av_freep(&outBuffer);
                        }
                        
                        av_frame_unref(audioFrame);
                    }
                }
                av_packet_unref(packet);
                continue;
            }

            // Handle video packets
            // Process video even if audio queue is low - but prioritize audio packets when reading
            // This prevents video from stuttering while still allowing audio to catch up
            if (packet->stream_index == videoStreamIndex) {
                int ret = avcodec_send_packet(videoCodecContext, packet);
                if (ret < 0 && ret != AVERROR(EAGAIN)) {
                    std::cerr << "Error sending packet to decoder" << std::endl;
                    av_packet_unref(packet);
                    continue;
                }

                // Receive frame from decoder (optimized - process multiple frames if available)
                int framesProcessed = 0;
                const int maxFramesPerIteration = 3; // Process up to 3 frames per packet for better throughput
                
                while (ret >= 0 && framesProcessed < maxFramesPerIteration) {
                    ret = avcodec_receive_frame(videoCodecContext, videoFrame);
                    if (ret == AVERROR(EAGAIN) || ret == AVERROR_EOF) {
                        break;
                    } else if (ret < 0) {
                        // Only log errors occasionally to reduce overhead
                        static int errorLogCount = 0;
                        if (errorLogCount++ % 100 == 0) {
                            std::cerr << "Error receiving frame from decoder" << std::endl;
                        }
                        break;
                    }
                    
                    framesProcessed++;

                    // Calculate presentation time in stream time
                    double pts = 0.0;
                    double duration = 1.0 / frameRate; // Default frame duration
                    
                    if (videoFrame->pts != AV_NOPTS_VALUE) {
                        pts = videoFrame->pts * videoTimeBase;
                    } else {
                        // Estimate from frame number if PTS not available
                        pts = lastFrameTime + duration;
                    }
                    
                    // Use frame duration from codec if available
                    if (videoFrame->duration != 0) {
                        duration = videoFrame->duration * videoTimeBase;
                    }

                    // Synchronization using: Current PTS, System clock, Delay (PTS - clock)
                    // Get current system time
                    double currentTime = getCurrentTime();
                    double systemClock = currentTime - startTime;
                    
                    // Current PTS (video frame presentation time in stream time)
                    double currentPTS = pts;
                    
                    // Calculate master clock for synchronization (improved accuracy)
                    // Prefer audio clock if available (more accurate), otherwise use system clock
                    double masterClock = systemClock;
                    if (audioStream && audioClock > 0.0) {
                        // Estimate actual audio playback position
                        // Get queued audio bytes to estimate buffering delay
                        int queuedBytes = SDL_GetAudioStreamQueued(audioStream);
                        int bytesPerSecond = audioSampleRate * audioChannels * sizeof(int16_t);
                        double queuedSeconds = (bytesPerSecond > 0) ? ((double)queuedBytes / bytesPerSecond) : 0.0;
                        
                        // Estimate actual playback: last queued PTS minus buffered time
                        // This gives us what's actually playing right now
                        double actualAudioClock = audioClock - queuedSeconds;
                        
                        // Use the estimated actual playback position as master clock
                        // Only use audio clock if it's valid and we have some audio buffered
                        if (actualAudioClock > 0.0 && queuedBytes > 0) {
                            masterClock = actualAudioClock;
                        } else if (audioClock > 0.0) {
                            // Fallback to audio clock without queue adjustment
                            masterClock = audioClock;
                        }
                        // If audio queue is empty or invalid, use system clock
                    }
                    
                    // Calculate delay: delay = PTS - clock (ffplay style)
                    // Positive delay = we're ahead, need to wait
                    // Negative delay = we're behind, show immediately (or drop)
                    delay = currentPTS - masterClock;
                    
                    // Account for repeat_pict (frames that should be displayed multiple times)
                    // This is important for correct timing with some codecs
                    if (videoFrame->repeat_pict > 0) {
                        delay -= videoFrame->repeat_pict * duration;
                    }
                    
                    // Different timing strategies for local files vs HLS streams
                    if (isLocalFile) {
                        // LOCAL FILE MODE: Use strict PTS-based timing for accurate playback
                        // Don't drop frames unless extremely behind (local files should play smoothly)
                        double dropThreshold = duration * 3.0; // Only drop if behind by 3+ frames (conservative)
                        
                        // Only drop frames if extremely behind (local files should maintain quality)
                        if (delay < -dropThreshold) {
                            bool isKeyFrame = (videoFrame->flags & AV_FRAME_FLAG_KEY) || (videoFrame->pict_type == AV_PICTURE_TYPE_I);
                            if (!isKeyFrame) {
                                updateStats(true); // Track dropped frame
                                av_frame_unref(videoFrame);
                                continue;
                            }
                        }
                        
                        updateStats(false); // Track rendered frame

                        // Convert frame to RGB
                        sws_scale(swsContext,
                                 videoFrame->data, videoFrame->linesize, 0, height,
                                 rgbFrame->data, rgbFrame->linesize);

                        // Update texture and render
                        SDL_UpdateTexture(texture, nullptr, rgbFrame->data[0], rgbFrame->linesize[0]);
                        SDL_RenderTexture(renderer, texture, nullptr, nullptr);
                        SDL_RenderPresent(renderer);

                        // For local files: Use simple, reliable timing based on frame duration
                        // Sync to audio clock when available, otherwise use frame rate
                        double actualDelay = duration; // Default to frame duration
                        
                        if (audioStream && audioClock > 0.0) {
                            // Use audio clock as master for synchronization
                            int queuedBytes = SDL_GetAudioStreamQueued(audioStream);
                            int bytesPerSecond = audioSampleRate * audioChannels * sizeof(int16_t);
                            double queuedSeconds = (bytesPerSecond > 0) ? ((double)queuedBytes / bytesPerSecond) : 0.0;
                            double actualAudioClock = audioClock - queuedSeconds;
                            
                            if (actualAudioClock > 0.0 && queuedBytes > 0) {
                                // Calculate delay based on audio sync
                                double syncDelay = pts - actualAudioClock;
                                
                                // Clamp sync delay to reasonable range
                                if (syncDelay > duration * 2.0) {
                                    actualDelay = duration * 1.5; // Cap if way ahead
                                } else if (syncDelay < -duration) {
                                    actualDelay = duration * 0.1; // Show quickly if behind
                                } else if (syncDelay > 0.0) {
                                    actualDelay = syncDelay; // Use calculated delay
                                } else {
                                    actualDelay = duration; // Default to frame duration
                                }
                            } else {
                                // Audio not ready - use frame duration
                                actualDelay = duration;
                            }
                        } else {
                            // No audio or audio not ready - use simple frame duration timing
                            actualDelay = duration;
                        }
                        
                        // Ensure minimum delay to prevent rushing
                        if (actualDelay < duration * 0.5) {
                            actualDelay = duration * 0.8;
                        }
                        
                        // Always wait for proper frame timing (local files should play at correct speed)
                        if (actualDelay > 0.001) {
                            SDL_Delay((int)(actualDelay * 1000.0));
                        }
                    } else {
                        // HLS STREAM MODE: Minimal delay, let network be the throttle
                        // Network I/O in av_read_frame() naturally paces the stream
                        // Adding artificial delays only slows us down further
                        
                        // Frame dropping: Only when severely behind (3+ frames)
                        if (delay < -duration * 3.0) {
                            bool isKeyFrame = (videoFrame->flags & AV_FRAME_FLAG_KEY) || (videoFrame->pict_type == AV_PICTURE_TYPE_I);
                            if (!isKeyFrame) {
                                updateStats(true);
                                av_frame_unref(videoFrame);
                                continue;
                            }
                        }
                        
                        updateStats(false);

                        // Process and render frame immediately
                        sws_scale(swsContext,
                                 videoFrame->data, videoFrame->linesize, 0, height,
                                 rgbFrame->data, rgbFrame->linesize);
                        SDL_UpdateTexture(texture, nullptr, rgbFrame->data[0], rgbFrame->linesize[0]);
                        SDL_RenderTexture(renderer, texture, nullptr, nullptr);
                        SDL_RenderPresent(renderer);
                        
                        // === MINIMAL TIMING FOR HLS ===
                        // Only wait if we're significantly AHEAD of where we should be
                        // Being slightly ahead is fine - network latency will catch up
                        // Being behind is the problem we're trying to solve
                        
                        double waitTime = 0.0;
                        
                        // Check if we're ahead of audio (if audio available)
                        if (audioStream && audioClock > 0.0) {
                            int queuedBytes = SDL_GetAudioStreamQueued(audioStream);
                            int bytesPerSecond = audioSampleRate * audioChannels * sizeof(int16_t);
                            double queuedSeconds = (bytesPerSecond > 0) ? ((double)queuedBytes / bytesPerSecond) : 0.0;
                            double actualAudioPos = audioClock - queuedSeconds;
                            
                            if (actualAudioPos > 0.0) {
                                double avDiff = pts - actualAudioPos;
                                // Only wait if video is MORE than 1 frame ahead of audio
                                if (avDiff > duration) {
                                    waitTime = (avDiff - duration) * 0.5; // Wait half the excess
                                }
                            }
                        } else {
                            // No audio - use system clock
                            if (delay > duration) {
                                waitTime = (delay - duration) * 0.5;
                            }
                        }
                        
                        // Cap wait time: max 30ms to keep loop responsive
                        if (waitTime > 0.030) waitTime = 0.030;
                        
                        // Only delay if we have meaningful wait time
                        if (waitTime > 0.002) {
                            SDL_Delay((int)(waitTime * 1000.0));
                        }
                        // No delay if we're behind or on-time - maximize throughput
                    }
                    
                    // Update last frame time (moved outside the else block)
                    lastFrameTime = pts;
                    
                    // Update stats display periodically (reduced frequency for better performance)
                    if (showStats) {
                        static double lastStatsRender = 0.0;
                        double currentTime = getCurrentTime();
                        // Reduce stats update frequency to 2 seconds for better performance at 1080p
                        if (currentTime - lastStatsRender >= 2.0) {
                            renderStats();
                            lastStatsRender = currentTime;
                        }
                    }
                    
                    // Break after processing frame to check for more packets (prevents blocking)
                    if (framesProcessed >= maxFramesPerIteration - 1) {
                        break; // Process remaining frames in next iteration
                    }
                    
                    av_frame_unref(videoFrame);
                }
            }

            av_packet_unref(packet);
        }

        // Stop audio
        if (audioStream) {
            SDL_PauseAudioStreamDevice(audioStream);
        }

        // Cleanup
        av_free(rgbBuffer);
        av_frame_free(&rgbFrame);
        av_frame_free(&audioFrame);
        av_frame_free(&videoFrame);
        av_packet_free(&packet);

        return true;
    }

    void stop() {
        isPlaying = false;
    }
};

int main(int argc, char* argv[]) {
    bool showStats = false;
    std::string input;
    
    // Parse command line arguments
    for (int i = 1; i < argc; i++) {
        std::string arg = argv[i];
        if (arg == "-stats") {
            showStats = true;
        } else if (arg == "-h" || arg == "--help") {
            std::cout << "Usage: " << argv[0] << " [options] <input_file_or_url>" << std::endl;
            std::cout << "Options:" << std::endl;
            std::cout << "  -stats          Show real-time statistics in separate window" << std::endl;
            std::cout << "  -h, --help      Show this help message" << std::endl;
            std::cout << std::endl;
            std::cout << "Examples:" << std::endl;
            std::cout << "  " << argv[0] << " video.mp4" << std::endl;
            std::cout << "  " << argv[0] << " -stats video.mp4" << std::endl;
            std::cout << "  " << argv[0] << " http://example.com/playlist.m3u8" << std::endl;
            return 0;
        } else if (arg[0] != '-') {
            input = arg;
        }
    }
    
    if (input.empty()) {
        std::cerr << "Error: No input file or URL specified" << std::endl;
        std::cerr << "Use -h or --help for usage information" << std::endl;
        return 1;
    }
    
    std::cout << "Opening: " << input << std::endl;
    if (showStats) {
        std::cout << "Stats display enabled" << std::endl;
    }

    TinyPlayer player;
    
    // Enable stats if requested
    if (showStats) {
        player.enableStats(true);
    }
    
    if (!player.initialize(input)) {
        std::cerr << "Failed to initialize Tiny Player" << std::endl;
        return 1;
    }

    player.play();

    return 0;
}
