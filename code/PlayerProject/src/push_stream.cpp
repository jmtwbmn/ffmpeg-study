#include<iostream>
#include<string>
#include "FFmpegPtr.h"
extern "C"{
    #include<libavformat/avformat.h>
    #include<libavutil/avutil.h>
    #include<libavutil/time.h>
}

int main(int argc, char const *argv[])
{
    if(argc<3)
    {
        std::cerr<<"输入本地输入文件以及推流地址"<<std::endl;
        return -1;
    }
    std::string input_file = argv[1];
    std::string output_url = argv[2];

    //1.打开文件并找到文件流
    AVFormatContextPtr in_fmt_ctx;
    AVFormatContext* raw_in = nullptr;
    if(avformat_open_input(&raw_in,input_file.c_str(),nullptr,nullptr)<0)
    {
        std::cerr<<"无法打开输入文件"<<std::endl;
        return -1;
    }
    in_fmt_ctx.reset(raw_in);

    if(avformat_find_stream_info(in_fmt_ctx.get(),nullptr)<0)
    {
        std::cerr<<"无法获取流信息"<<std::endl;
        return -1;
    }

    //2.创建，初始化输出文件上下文(RTMP指定flv格式)
    AVFormatContextOutPtr out_fmt_ctx;
    AVFormatContext* raw_out = nullptr;
    //区别于拉流端，拉流时open会自动检索地址初始化，但是推流端需要手动设定
    if(avformat_alloc_output_context2(&raw_out,nullptr,"flv",output_url.c_str())<0)
    {
        std::cerr<<"创建输出上下文失败"<<std::endl;
        return -1;
    }
    out_fmt_ctx.reset(raw_out);

    //3.复制输入流参数到输出流
    for(unsigned int i = 0;i<in_fmt_ctx->nb_streams;i++)
    {
        AVStream* in_stream = in_fmt_ctx.get()->streams[i];
        AVStream* out_stream = avformat_new_stream(out_fmt_ctx.get(),nullptr);

        //复制输入流参数到输出流
        avcodec_parameters_copy(out_stream->codecpar,in_stream->codecpar);

        //清除codec_tag,让ffmpeg自动分配适合容器的tag
        out_stream->codecpar->codec_tag = 0;
    }

    //4.打开输入IO，建立网络连接
    if(!(out_fmt_ctx.get()->oformat->flags & AVFMT_NOFILE))
    {   //aviod_open需要的是aviocontext**，&+.get()
        if(avio_open(&out_fmt_ctx.get()->pb,output_url.c_str(),AVIO_FLAG_WRITE)<0)
        {
            std::cerr<<"无法连接到推流服务器"<<std::endl;
            return -1;
        }
    }

    //5.输入文件头
    if(avformat_write_header(out_fmt_ctx.get(),nullptr)<0)
    {
        std::cerr<<"写入文件头失败"<<std::endl;
        return -1;
    }
    std::cout<<"推流开始,按ctrl+c停止"<<std::endl;

    //6.核心：读包-转换时间基-送包
    AVPacketPtr pkt (av_packet_alloc());
    int64_t start_time = av_gettime(); //记录推流真实开始的时间

    static int64_t first_dts = AV_NOPTS_VALUE;
    while(true)
    {
        int ret = av_read_frame(in_fmt_ctx.get(),pkt.get());
        if(ret <0)
        {
            std::cerr<<"读到文件末尾/发生错误"<<std::endl;
            break;
        }
        AVStream* in_stream = in_fmt_ctx->streams[pkt->stream_index];
        AVStream* out_stream = out_fmt_ctx->streams[pkt->stream_index];

        //核心:时间基转换:把输入文件的pts转换成输出文件flv的pts
        av_packet_rescale_ts(pkt.get(),in_stream->time_base,out_stream->time_base);
        pkt->pos = 0;       //清除文件中位置信息

        //如果不加-re的全速推流，服务器运行过快会被撑爆，导致卡顿
        //这里计算pts延迟，人为让推流速度和播放速度一致
        int64_t pts_time = av_rescale_q(pkt->dts,out_stream->time_base,AVRational{1,AV_TIME_BASE});

        int64_t current_time = av_gettime() - start_time;

        //dts是媒体轴上的绝对位置，是固定的偏移量，每次用pts-first_dts，就可以用来和时间轴比较时间了。
        if(first_dts == AV_NOPTS_VALUE)
        {
            first_dts = pts_time;
        }
            pts_time -= first_dts;
        
        if(pts_time>current_time)
        {   //推流过快，休眠等待
            av_usleep(pts_time-current_time);
        }

        //发送数据包
        if(av_interleaved_write_frame(out_fmt_ctx.get(),pkt.get())<0)
        {
            std::cerr<<"发送数据包失败"<<std::endl;
            break;
        }
        //复用增加效率，减少损耗
        av_packet_unref(pkt.get());
    }

    //7.写入文件尾并清理
    av_write_trailer(out_fmt_ctx.get());
    if(!(out_fmt_ctx->oformat->flags & AVFMT_NOFILE))
    {   //avio_closep需要的是AVIOContext**
        avio_closep(&out_fmt_ctx->pb);
    }
    std::cout<<"推流结束"<<std::endl;
    return 0;
}
