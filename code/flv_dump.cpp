#include <fstream>
#include <iostream>
#include <cstdio>

int main(int argc, char const *argv[])
{
    if(argc < 2){std::cerr<<"用法"<<argv[0]<<"file.flv\n";}
    
    std::ifstream file(argv[1],std::ios::binary);
    if(!file){std::cerr<<"打不开"<<argv[1]<<"\n";return -1;}

    unsigned char buf[16];
    file.read(reinterpret_cast<char*>(buf),16);
    if(file.gcount()!=16){std::cerr<<"文件太短\n";return -1;}








    return 0;
}
