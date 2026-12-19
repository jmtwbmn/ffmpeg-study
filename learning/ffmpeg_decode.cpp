#include <iostream>
#include <fstream>
extern "C"{
#include <libavformat/avformat.h>
#include <libavcodec/avcodec.h>
#include <libavutil/avutil.h>
}

/*
 * ================================
 * FFmpeg 解码程序 —— 复习笔记
 * ================================
 *
 * 1. 打开媒体文件
 *    avformat_open_input()
 *
 * 2. 获取媒体流信息
 *    avformat_find_stream_info()
 *
 * 3. 遍历 streams
 *    找到视频流和音频流
 *
 * 4. 根据 codec_id 找解码器
 *    avcodec_find_decoder()
 *
 * 5. 创建并配置解码器上下文
 *    avcodec_alloc_context3()
 *    avcodec_parameters_to_context()
 *
 * 6. 打开解码器
 *    avcodec_open2()
 *
 * 7. 循环读取压缩数据
 *    av_read_frame()
 *
 * 8. Packet 送入解码器
 *    avcodec_send_packet()
 *
 * 9. 从解码器取出 Frame
 *    avcodec_receive_frame()
 *
 * 10. 输出原始数据
 *     视频 → YUV
 *     音频 → PCM
 *
 * 最重要：
 *
 *     文件
 *      ↓
 *   AVPacket
 *      ↓
 *    解码器
 *      ↓
 *    AVFrame
 *      ↓
 *   YUV / PCM
 *
 * AVPacket = 压缩数据
 * AVFrame  = 解码后的原始数据
 *
 * 注：2026-12-19 按 FFmpeg 8 的新 API 修订：
 * av_register_all / stream->codec / avcodec_decode_video2 等旧接口已移除，
 * 改为 avcodec_parameters_to_context + send/receive 模型。
 */


// 打开一路流的解码器，失败返回 nullptr
static AVCodecContext* open_decoder(AVStream* stream)
{
    const AVCodec* dec = avcodec_find_decoder(stream->codecpar->codec_id);
    if (!dec) return nullptr;
    AVCodecContext* ctx = avcodec_alloc_context3(dec);
    if (!ctx) return nullptr;
    if (avcodec_parameters_to_context(ctx, stream->codecpar) < 0 ||
        avcodec_open2(ctx, dec, nullptr) < 0) {
        avcodec_free_context(&ctx);
        return nullptr;
    }
    return ctx;
}

int main(int argc,char** argv)
{
    if(argc<2)
    {
      std::cout<<"用法："<<argv[0]<<" <视频文件> "<<std::endl;
      return -1;
    }
    AVFormatContext* fmt_ctx = nullptr;
    int ret = avformat_open_input(&fmt_ctx,argv[1],nullptr,nullptr);
    if(ret != 0)
    {
        std::cout<<"打开文件失败"<<std::endl;
        return -1;
    }
    avformat_find_stream_info(fmt_ctx,nullptr);

    std::cout << "文件名: " << argv[1] << std::endl;
    std::cout << "时长: " << fmt_ctx->duration / AV_TIME_BASE << " 秒" << std::endl;

    int video_stream_idx = -1;
    int audio_stream_idx = -1;
    AVCodecContext* video_codec_ctx = nullptr;
    AVCodecContext* audio_codec_ctx = nullptr;

    for (unsigned int i = 0; i < fmt_ctx->nb_streams; i++) {
        AVStream* stream = fmt_ctx->streams[i];

        std::cout << "流 #" << i << ": ";
        if (stream->codecpar->codec_type == AVMEDIA_TYPE_VIDEO && video_stream_idx < 0) {
            video_stream_idx = i;
            video_codec_ctx = open_decoder(stream);
            std::cout << "视频, 编码: " << avcodec_get_name(stream->codecpar->codec_id)<< std::endl;
            std::cout << "分辨率:"<<stream->codecpar->width <<"x"<<stream->codecpar->height<<std::endl;
        }else if(stream->codecpar->codec_type == AVMEDIA_TYPE_AUDIO && audio_stream_idx < 0){
            audio_stream_idx = i;
            audio_codec_ctx = open_decoder(stream);
            std::cout << "音频, 编码: " << avcodec_get_name(stream->codecpar->codec_id)<< std::endl;
            std::cout << "采样率:"<<stream->codecpar->sample_rate<<std::endl;
        }else{
            std::cout<<"其他流"<<std::endl;
        }
    }

    std::ofstream yuv_out("output.yuv", std::ios::binary);
    std::ofstream pcm_out("output.pcm", std::ios::binary);

    AVPacket* pkt = av_packet_alloc();
    AVFrame* frame = av_frame_alloc();

    // 从解码器取帧并写出，直到 EAGAIN/EOF
    auto drain = [&](AVCodecContext* ctx, bool is_video) {
        while (avcodec_receive_frame(ctx, frame) == 0) {
            if (is_video) {
                int h = ctx->height;
                // linesize 可能带对齐填充，这里按整行写出（复习版从简）
                yuv_out.write((char*)frame->data[0], frame->linesize[0]*h);
                yuv_out.write((char*)frame->data[1], frame->linesize[1]*h/2);
                yuv_out.write((char*)frame->data[2], frame->linesize[2]*h/2);
            } else {
                int bytes_per_sample = av_get_bytes_per_sample(ctx->sample_fmt);
                int ch = ctx->ch_layout.nb_channels;
                if (av_sample_fmt_is_planar(ctx->sample_fmt)) {
                    // 平面格式：每声道一块，逐声道写
                    for (int c = 0; c < ch; c++)
                        pcm_out.write((char*)frame->data[c],
                                      frame->nb_samples * bytes_per_sample);
                } else {
                    pcm_out.write((char*)frame->data[0],
                                  frame->nb_samples * bytes_per_sample * ch);
                }
            }
            av_frame_unref(frame);
        }
    };

    while( av_read_frame(fmt_ctx, pkt) == 0 )
    {
        if(pkt->stream_index == video_stream_idx && video_codec_ctx)
        {
            if (avcodec_send_packet(video_codec_ctx, pkt) == 0)
                drain(video_codec_ctx, true);
        }
        else if(pkt->stream_index == audio_stream_idx && audio_codec_ctx)
        {
            if (avcodec_send_packet(audio_codec_ctx, pkt) == 0)
                drain(audio_codec_ctx, false);
        }
        av_packet_unref(pkt);
    }
    // 冲刷解码器里残留的帧
    if (video_codec_ctx) { avcodec_send_packet(video_codec_ctx, nullptr); drain(video_codec_ctx, true); }
    if (audio_codec_ctx) { avcodec_send_packet(audio_codec_ctx, nullptr); drain(audio_codec_ctx, false); }

    yuv_out.close();
    pcm_out.close();
    av_frame_free(&frame);
    av_packet_free(&pkt);
    avcodec_free_context(&video_codec_ctx);
    avcodec_free_context(&audio_codec_ctx);
    avformat_close_input(&fmt_ctx);
    return 0;
}
