#include <fstream>
#include <iostream>
#include <cstdio>

int main(int argc, char const *argv[])
{
    if(argc < 2){std::cerr<<"用法"<<argv[0]<<"file.flv\n";return -1;}
    
    std::ifstream file(argv[1],std::ios::binary);
    if(!file){std::cerr<<"打不开"<<argv[1]<<"\n";return -1;}

    unsigned char buf[12];
    file.read(reinterpret_cast<char*>(buf),sizeof(buf));
    if(file.gcount()!=static_cast<std::streamsize>(sizeof(buf))){std::cerr<<"文件太短\n";return -1;}

    unsigned char buf1[10];
    
    if((!buf[0]=='F'&&buf[1]=='L'&&buf[2]=='V'))
    {
        printf("文件格式不是flv\n");
    }

    int version = buf[3];

    int hasvideo = (buf[4] & 0x01) ? 1:0;
    int hasaudio = (buf[4] & 0x04)? 1:0;


    std::uint32_t dataOffset =
          (static_cast<std::uint32_t>(buf[5]) << 24)
        | (static_cast<std::uint32_t>(buf[6]) << 16)
        | (static_cast<std::uint32_t>(buf[7]) <<  8)
        |  static_cast<std::uint32_t>(buf[8]);

    printf("FLV %c%c%c , v=%d , video=%d ,audio=%d , dataoffset = %u\n",buf[0],buf[1],buf[2],version,hasvideo,hasaudio,dataOffset);

    for(int i = 0;i<10;i++)
    {   
       buf1 = file.read(tag,11);
       int tagTpye = buf[0];
       uint32_t datasize = (buf[1]<<16 | (buf[2]<<8) | buf[3]);
       uint32_t timestamp = (buf[7]<<24) | (buf[4]<<16) | (buf[5]<<8) | buf[6]; 
    }
  
    
    printf("\n");
    

    return 0;
}
