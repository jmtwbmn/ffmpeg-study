#include<iostream>
#include<string>
#include<fstream>
#include<vector>
#include<cstdio>
#include<unordered_map>
#include<algorithm>
#include<cstdint>

struct ChunkStream{

uint32_t timestamp = 0;
uint32_t tsField = 0;
uint32_t messageLength = 0;
uint8_t messageTypeId = 0;
uint32_t messageStreamId = 0;

std::vector<char> payload;
};


bool readN(std::ifstream& f,unsigned char* buf,size_t n)
{
    f.read(reinterpret_cast<char*>(buf),n);
    return f.gcount() == static_cast<std::streamsize>(n);
}

//读函数
static uint32_t be24(const unsigned char* p)
{
    return (static_cast<uint32_t>(p[0])<<16)
    |       (static_cast<uint32_t>(p[1])<<8)
    |       static_cast<uint32_t>(p[2]);
}

static uint32_t be32(const unsigned char* p)
{
    return (static_cast<uint32_t>(p[0])<<24)
    |      (static_cast<uint32_t>(p[1])<<16)
    |       (static_cast<uint32_t>(p[2])<<8)
    |       static_cast<uint32_t>(p[3]);
}

static uint32_t le32(const unsigned char* p)
{
    return static_cast<uint32_t>(p[0])
    |      (static_cast<uint32_t>(p[1])<<8)
    |       (static_cast<uint32_t>(p[2])<<16)
    |       (static_cast<uint32_t>(p[3])<<24);
}


int main(int argc, char const *argv[])
{
    
    if(argc<2){std::cerr<<"用法"<<argv[0]<<"sample.bin\n";return -1;}
   
    std::ifstream f(argv[1],std::ios::binary);
    if(!f){std::cerr<<"打不开"<<argv[1]<<"\n";return -1;}

    uint32_t chunkSize = 128;
    std::unordered_map<int,ChunkStream> streams;
    int msgCount = 0;
    while(true)
    {
        //1.basic header
        unsigned char b0 =0;
        if(!readN(f,&b0,1)) break;  //没读到就是没了

        int fmt = b0 >>6;   //高两位
        int csid = b0 & 0x3F;       //低六位

        if(csid <2)
        {
            //csid =0读1字节，csid=1读2字节，值+64
            unsigned char ext[2] = {0,0} ;
            if(!readN(f,ext,csid +1 ))break;
            csid = (ext[0] | (ext[1] << 8))+64;         //两位,0的时候ext[1]就是空的，1的时候加上，再加上64实现拓展
        }

        /*std::printf("fmt=%d csid=%d\n",fmt,csid);   //用于后续调试 */

        //2.取通道状态
        ChunkStream& st = streams[csid];    //引用
        bool isNew = st.payload.empty();    //空 = 新消息，非空 = 续块

        //3.按fmt读message header
        if(fmt == 0)
        {
            unsigned char h[11];
            if(!readN(f,h,11)) break;
            st.tsField = be24(h);
            st.messageLength = be24(h+3);
            st.messageTypeId = h[6];
            st.messageStreamId = le32(h+7);
        }
        else if(fmt == 1)
        {
            unsigned char h[7];
            if(!readN(f,h,7)) break;
            st.tsField = be24(h);
            st.messageLength = be24(h+3);
            st.messageTypeId = h[6];
        }
        else if(fmt==2)
        {
            unsigned char h[3];
            if(!readN(f,h,3)) break;
            st.tsField = be24(h);
        }

        //fmt=3，0字节，沿用上一条

        /*std::printf("fmt=%d,csid=%d,type=%d,len=%u,tsField=%u\n",
                fmt,csid,st.messageTypeId,st.messageLength,s.tsField);
        */

        //4.拓展时间戳
        uint32_t tsValue = st.tsField;
        if(st.tsField == 0xFFFFFF)
        {
            unsigned char e[4];
            if(!readN(f,e,4)) break;
            tsValue = be32(e);
        }

        //5.算时间戳
        if(fmt ==0 ) st.timestamp = tsValue;        //绝对值
        else if(isNew) st.timestamp += tsValue;     //增量，续块不加

        //6.读数据区
        size_t need = st.messageLength -st.payload.size();
        size_t take = std::min<size_t>(need,chunkSize);

        std::vector<char> tmp(take);
        if(!readN(f,reinterpret_cast<unsigned char*>(tmp.data()),take)) break;
        st.payload.insert(st.payload.end(),tmp.begin(),tmp.end());
        
        //7.拼满则输出
        if(st.payload.size() == st.messageLength)
        {
            ++msgCount;
            std::printf("#%-3d csid=%-3d type=%-3d size=%-4u ts=%u\n",
                        msgCount, csid, st.messageTypeId,
                        st.messageLength, st.timestamp);
                
            //setchunksize立刻生效
            if(st.messageTypeId == 1 && st.payload.size() >=4){
                chunkSize = be32(reinterpret_cast<const unsigned char*>(st.payload.data()));
            }
            st.payload.clear();
        }


    }







return 0;
}