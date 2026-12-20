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

bool hasPrev = false;   //状态标记，通道前序有没有消息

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
    bool truncated = false;

    while(true)
    {
        //1.basic header
        unsigned char b0 =0;
        //文件开始的位置开始判断payload,没读到就是没了，但是要判断截断还是EOF
        if(!readN(f,&b0,1))
        {
            for(auto& it : streams)
            { 
                if(!(it.second.payload.empty()))
                {   
                    truncated = true;
                    break;
                }
                
            }
            break;
        }


        int fmt = b0 >>6;   //高两位
        int csid = b0 & 0x3F;       //低六位

        if(csid <2)
        {
            //csid =0读1字节，csid=1读2字节，值+64
            unsigned char ext[2] = {0,0} ;
            if(!readN(f,ext,csid +1 ))
            {
                truncated = true;
                break;
            }
            csid = (ext[0] | (ext[1] << 8))+64;         //两位,0的时候ext[1]就是空的，1的时候加上，再加上64实现拓展
        }

        /*std::printf("fmt=%d csid=%d\n",fmt,csid);   //用于后续调试 */

        //2.取通道状态
        ChunkStream& st = streams[csid];    //引用
        bool isNew = st.payload.empty();    //空 = 新消息，非空 = 续块

        //这里是一处严谨排查，一个旧的消息没处理完，就不要放新的进来，0,1,2都是带新头的，所以!=3
        if(isNew == false && fmt!=3)
        {
            std::cerr<<"旧消息没处理完，新消息暂时无法进入"<<std::endl;
            return 1;
        }
        //3.按fmt读message header
        if(fmt == 0)
        {
            unsigned char h[11];
            if(!readN(f,h,11)) 
            {
                truncated = true;
                break;
            }
            st.tsField = be24(h);
            st.messageLength = be24(h+3);
            st.messageTypeId = h[6];
            st.messageStreamId = le32(h+7);
            st.hasPrev = true;
        }
        else if(fmt == 1)
        {   
            if(!st.hasPrev)
            {
                std::cerr<<"fmt=1的值不是继承的"<<std::endl;
                return 1;
            }
            unsigned char h[7];
            if(!readN(f,h,7)) 
            {
                truncated = true;
                break;
            }
            st.tsField = be24(h);
            st.messageLength = be24(h+3);
            st.messageTypeId = h[6];
            st.hasPrev = true;
        }
        else if(fmt==2)
        {   
            if(!st.hasPrev)
            {
                std::cerr<<"fmt=2的值不是继承的"<<std::endl;
                return 1;
            }
            unsigned char h[3];
            if(!readN(f,h,3))
            {
                truncated = true;
                break;
            }
            st.tsField = be24(h);
            st.hasPrev = true;
        }

        //fmt=3，0字节，沿用上一条
        else if(fmt==3){
            if(!st.hasPrev)
            {   
                std::cerr<<"fmt为3的时候不是继承的,是报错的"<<std::endl;
                return 1;
            }
        }   

        /*std::printf("fmt=%d,csid=%d,type=%d,len=%u,tsField=%u\n",
                fmt,csid,st.messageTypeId,st.messageLength,s.tsField);
        */

        //4.拓展时间戳
        uint32_t tsValue = st.tsField;
        if(st.tsField == 0xFFFFFF)
        {
            unsigned char e[4];
            if(!readN(f,e,4)) 
            {
                truncated = true;
                break;
            }
            tsValue = be32(e);
        }

        //5.算时间戳
        if(fmt ==0 ) st.timestamp = tsValue;        //绝对值
        else if(isNew) st.timestamp += tsValue;     //增量，续块不加

        //6.读数据区
        size_t need = st.messageLength -st.payload.size();
        size_t take = std::min<size_t>(need,chunkSize);

        std::vector<char> tmp(take);
        if(!readN(f,reinterpret_cast<unsigned char*>(tmp.data()),take))
        {
            truncated = true;
            break;
        }
        st.payload.insert(st.payload.end(),tmp.begin(),tmp.end());
        
        //7.拼满则输出
        if(st.payload.size() == st.messageLength)
        {
            ++msgCount;
            std::printf("#%-3d csid=%-3d type=%-3d size=%-4u ts=%u\n",
                        msgCount, csid, st.messageTypeId,
                        st.messageLength, st.timestamp);
                
            //setchunksize立刻生效
            if(st.messageTypeId == 1){
                
                //规范的payload值是4字节，小于就不成立
                if(st.payload.size()<4)
                {
                    std::cerr<<"缓冲区值小于4报错"<<std::endl;
                    return 1;
                }
                
                //chunksize校验，一是最高位不能为1,其次不能为0
                uint32_t v = be32(reinterpret_cast<const unsigned char*>(st.payload.data()));
                if((v==0)||(v& 0X80000000u)!=0)
                {
                   std::cerr<<"非法chunksize:"<<v<<std::endl;
                   return 1;
                }
                else
                    chunkSize = v;
                
            }
            st.payload.clear();
        }


    }
    if(truncated == true)
    {
        std::cerr<<"文件截断,已解析"<<msgCount<<"条消息"<<std::endl;
    }


return (truncated==true)?1:0;
}