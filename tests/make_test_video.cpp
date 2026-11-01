// 生成自有测试素材，不依赖下载、FFmpeg 或用户的视频。
#include "common.h"
#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <mferror.h>
#include <iostream>
#include <vector>
int wmain(int argc, wchar_t** argv) {
    if (argc != 3) { std::cerr << "make_test_video <output.mp4> <30|60>\n"; return 1; }
    const UINT fps = static_cast<UINT>(_wtoi(argv[2]));
    if (fps != 30 && fps != 60) return 1;
    const HRESULT com = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    if (FAILED(com)) return 1;
    bool started = false;
    int result = 0;
    try {
        Check(MFStartup(MF_VERSION), "MFStartup");
        started = true;
        ComPtr<IMFSinkWriter> writer;
        Check(MFCreateSinkWriterFromURL(argv[1], nullptr, nullptr, &writer), "Create MP4 writer");
        constexpr UINT width = 1920, height = 1080;
        ComPtr<IMFMediaType> output;
        Check(MFCreateMediaType(&output), "Create output type");
        Check(output->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video), "Video type");
        Check(output->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_H264), "H264");
        Check(output->SetUINT32(MF_MT_AVG_BITRATE, 6000000), "Bit rate");
        Check(output->SetUINT32(MF_MT_INTERLACE_MODE, MFVideoInterlace_Progressive), "Progressive");
        Check(MFSetAttributeSize(output.Get(), MF_MT_FRAME_SIZE, width, height), "Frame size");
        Check(MFSetAttributeRatio(output.Get(), MF_MT_FRAME_RATE, fps, 1), "Frame rate");
        Check(MFSetAttributeRatio(output.Get(), MF_MT_PIXEL_ASPECT_RATIO, 1, 1), "Aspect ratio");
        DWORD stream{};
        Check(writer->AddStream(output.Get(), &stream), "Add video stream");
        ComPtr<IMFMediaType> input;
        Check(MFCreateMediaType(&input), "Create input type");
        Check(output->CopyAllItems(input.Get()), "Copy video attributes");
        Check(input->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_RGB32), "RGB input");
        Check(writer->SetInputMediaType(stream, input.Get(), nullptr), "Set input format");
        Check(writer->BeginWriting(), "Begin encoding");
        const UINT colors[]{0x26364a, 0x4488aa, 0x66bb99, 0xddaa55, 0xcc7766, 0x9966aa};
        for (UINT frame = 0; frame < fps * 2; ++frame) {
            ComPtr<IMFMediaBuffer> buffer;
            Check(MFCreateMemoryBuffer(width * height * 4, &buffer), "Frame allocation");
            BYTE* bytes{};
            Check(buffer->Lock(&bytes, nullptr, nullptr), "Lock buffer");
            auto pixels = reinterpret_cast<UINT*>(bytes);
            for (UINT y = 0; y < height; ++y) {
                for (UINT x = 0; x < width; ++x) {
                    UINT color = colors[x * 6 / width];
                    const UINT cursor = frame * width / (fps * 2);
                    if (x >= cursor && x < cursor + 30) color = 0xffffff;
                    if (y < 40 || y > height - 40) color = 0x121820;
                    pixels[y * width + x] = color;
                }
            }
            Check(buffer->Unlock(), "Unlock buffer");
            Check(buffer->SetCurrentLength(width * height * 4), "Frame length");
            ComPtr<IMFSample> sample;
            Check(MFCreateSample(&sample), "Create sample");
            Check(sample->AddBuffer(buffer.Get()), "Set pixels");
            const LONGLONG time = 10000000LL * frame / fps;
            Check(sample->SetSampleTime(time), "Frame timestamp");
            Check(sample->SetSampleDuration(10000000LL * (frame + 1) / fps - time), "Frame duration");
            Check(writer->WriteSample(stream, sample.Get()), "Encode frame");
        }
        Check(writer->Finalize(), "Finalize MP4");
        std::cout << "Created 1920x1080 H.264 MP4, " << fps << " fps, 2 seconds\n";
    } catch (const HrError& e) {
        std::wcerr << Describe(e) << L'\n';
        result = 1;
    }
    if (started) MFShutdown();
    CoUninitialize();
    return result;
}
