#include<iostream>
#include<sys/socket.h>
#include<netinet/in.h>
#include<unistd.h>
#include<string>
#include<unordered_map>
#include<sys/epoll.h>
#include<fcntl.h>
#include<cerrno>
#include<vector>
#include<cstdio>
#include <vector>
#include <queue>
#include <thread>
#include <mutex>
#include <condition_variable>
#include <functional>

//map1的结构体
struct Conn {
        int fd;
        std::vector<char> sendq;    //待发送的数据
        size_t sent =0;             //已经发送到sendq的哪个位置
    };

    //提前声明容器，贯穿全局
    std::unordered_map<int,Conn> map1;

    std::mutex mtx;
    int  epoll_fd = 0;
    
     // 4MB ≈ 2 秒 1080p 积压。超过说明对端已经跟不上，留着只会吃内存。
    static const size_t HIGH_WATER_MARK = 4 * 1024 * 1024;

int queue_send(Conn& c, const char* data , size_t len)
{   
    
    //队列还有积压，追加到队尾，等 EPOLLOUT
    if(c.sent < c.sendq.size())
    {
        c.sendq.insert(c.sendq.end(),data,data + len);
        return 0;
    }
    //队列空了，直接发试试
        ssize_t n = send(c.fd,data,len,MSG_NOSIGNAL);
      //全部发完了就直接返回
      if(n == (ssize_t)len) return 0;

      //如果n还在len之内,说明发了一部分，剩下的到队列
      if(n<(ssize_t)len && n>0)
      {
        c.sendq.insert(c.sendq.end(),data+n,data+len);
        return 0;
      }
      //返回-1看errno
      if(n ==-1)
      {
       
        //内核缓冲区满了，进队列等待
        if(errno == EAGAIN || errno == EWOULDBLOCK) 
        {
         c.sendq.insert(c.sendq.end(),data,data+len);
         return 0;
        }
         //被信号打断重试
        else if(errno == EINTR) 
        {   
            n = send(c.fd,data,len,MSG_NOSIGNAL);
           if(n == (ssize_t)len) return 0;      //这次全发完了
           if(n > 0)                            //这次发了一部分，剩下的进队列
           {
            c.sendq.insert(c.sendq.end(),data+n,data+len);
            return 0;
           }
           if(n == -1 && (errno == EAGAIN || errno == EWOULDBLOCK))
           {
            c.sendq.insert(c.sendq.end(),data,data+len);   //一个都没发出去，全部进队列
            return 0;
           }
        }
        //连接坏了，-1退出调用对应处理方法
        return -1;
      }
    return 0;
    }

//把队列里剩下的数据尽量发出去
//返回 0：正常（可能还有剩，等下次 EPOLLOUT）
//返回 -1：连接坏了，调用方负责清理
int flush_sendq(Conn& c)
{
    while(c.sent < c.sendq.size())
    {   
        ssize_t n = send(c.fd,c.sendq.data()+c.sent,c.sendq.size()-c.sent,MSG_NOSIGNAL);
        if(n>0){ c.sent += n; continue;}        //没发完继续发
        if(n == -1 && errno == EINTR) continue;   //打断了重试
        if(n==-1 && (errno == EAGAIN || errno == EWOULDBLOCK))
        return 0;       //堵塞了，等待EPOLLOUT
        return -1;
    }
    c.sendq.clear();    //全部发完，清空队列
    c.sent = 0;         //重置标记
    return 0;
}

class ThreadPool {
public:
    explicit ThreadPool(size_t n);
    ~ThreadPool();
    void submit(std::function<void()> task);

private:
    std::vector<std::thread> workers;
    std::queue<std::function<void()>> tasks;
    std::mutex mtx;
    std::condition_variable cond;
    bool stop = false;
};
ThreadPool::ThreadPool(size_t n) {
    // TODO: for (size_t i = 0; i < n; ++i) workers.emplace_back([this] { ... });
    for(size_t i=0;i<n;i++)
    {
        workers.emplace_back([this]{
        while(true)
        {
            std::function<void()> task;
            {
            std::unique_lock<std::mutex> lock(mtx);
            cond.wait(lock,[&]{return !tasks.empty() || stop;});
            if(tasks.empty() && stop)
            return;
            task = std::move(tasks.front());
            tasks.pop();
            }
            task();
        }
           
        });
     }

}
ThreadPool::~ThreadPool() {
    // TODO
        {   
            std::lock_guard<std::mutex> lock(mtx);
            stop = true;
        }
        cond.notify_all();
        for(auto& i : workers)
        {
           i.join();
        }
}

void ThreadPool::submit(std::function<void()> task) {
    // TODO: 加锁 → push → 解锁 → notify_one（零参数！）
    {
    std::unique_lock<std::mutex> lock(mtx);
    tasks.push(std::move(task));
    }

    cond.notify_one();

}



void send_to_all(int from_fd,const char* data,int lenth)
{    
    std::vector<int> delete1 ={};
    std::lock_guard<std::mutex> lock(mtx);
    for(auto& i : map1)
    {   
        Conn& conn = i.second;
        if(i.first == from_fd)continue;

        //连接坏了，记账，等遍历结束统一清理
        if(queue_send(conn, data ,lenth) == -1)
        {
            delete1.push_back(i.first);
            continue;
        }

        //水位判断
        if(i.second.sendq.size()> HIGH_WATER_MARK)
        {
            delete1.push_back(i.first);
            continue;
        }

        //送入发送队列
        if(conn.sent<conn.sendq.size())
        {
        struct epoll_event emp;
        emp.events = EPOLLIN | EPOLLET | EPOLLOUT;
        emp.data.fd = i.first;
        epoll_ctl(epoll_fd,EPOLL_CTL_MOD,i.first,&emp);
        }
    }
    //同时清理水位限制和返回错误(-1)
                for(size_t i = 0;i<delete1.size();i++)
                {   
                    int k = delete1[i];
                    epoll_ctl(epoll_fd,EPOLL_CTL_DEL,k,NULL);
                    close(k);
                    map1.erase(k);
                    
                }

    // 这里原来有一行 printf("收到%d个字节: %.*s\n", ...)
    // 文本时代它能看清内容，现在 data 是 FLV 二进制，%s 会打成乱码刷屏。
    // 而且每帧都打一次，一秒几十行，把终端刷死。
    // 想确认在转发，用下面这个：每 100 次打印一次累计字节数。
    static long long total_bytes = 0;
    total_bytes += lenth;
    static int call_count = 0;
    if(++call_count % 100 == 0)
        printf("已转发 %d 次, 累计 %lld 字节\n", call_count, total_bytes);

}


int main(int argc,char* argv[])
{   
    // 只有 1 个 worker！
    // 文本聊天用 10 个没问题，但 FLV 是一条有序字节流：
    // 如果 recv#1 和 recv#2 被两个 worker 同时抢到，谁先发不确定，
    // 字节顺序一乱，ffplay 立刻花屏。
    // 一个 worker = 严格 FIFO，顺序天然正确。
    ThreadPool pool(1);

    int port = (argc>1)?atoi(argv[1]):9000;

    //定义一个计数器，表示ET的特点
    static long wait_count = 0;

    //1.创建TCP socekt,ipv4，流式传播
   
    int server_fd  =socket(AF_INET,SOCK_STREAM,0);
    if(server_fd == -1)
    {
        std::cerr<<"创建socekt失败"<<std::endl;
        return -1;
    }
     int opt = 1;
    setsockopt(server_fd, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt));

    //2.绑定ip和端口
    sockaddr_in server_addr{};
    server_addr.sin_family = AF_INET;
    server_addr.sin_addr.s_addr = INADDR_ANY;   //监听所有网卡

    // 9000：8888 是 MediaMTX 的 HLS 端口，别撞车
    server_addr.sin_port = htons(port);         //htons把主机字节序转为网络字节序

    if(bind(server_fd,(struct sockaddr*)&server_addr,sizeof(server_addr))==-1)
    {
        std::cerr<<"绑定端口失败"<<std::endl;
        return -1;
    }


    //3.开始监听
    if(listen(server_fd,SOMAXCONN)==-1)
    {
        std::cerr<<"当前端口已被占用"<<std::endl;
        return -1;
        
    }
    std::cout<<"服务端启动,正在监听9000端口"<<std::endl;

    //创建epoll实例，返回一个fd
    epoll_fd = epoll_create1(0);
    //构造事件结构体
    struct epoll_event ev;
    ev.events = EPOLLIN | EPOLLET; //可读,且在服务端标记ET边缘触发
    ev.data.fd = server_fd; //关联的fd
    //注册，修改，删除要监听的fd
    epoll_ctl(epoll_fd,EPOLL_CTL_ADD,server_fd,&ev);


    //设置非阻塞
    int flags = fcntl(server_fd,F_GETFL);
    fcntl(server_fd,F_SETFL,flags | O_NONBLOCK);

    //4.等待客户端连接(三次握手)
    sockaddr_in client_addr{};
    socklen_t client_len = sizeof(client_addr);
   
    //5.接收数据
    char buffer[1024 * 64] = {0};
    
    struct epoll_event evs[64];
    while(true)
    {
        int n =  epoll_wait(epoll_fd,evs,64,-1);
        if(n<0)
        {
            if(errno == EINTR) continue;     //被信号打断，再试一次
            perror("epoll_wait");           //真出错了，记录日志
            break;                          //退出循环
        }
        wait_count++;
        for(int i=0;i<n;i++)
        {
            if(evs[i].data.fd == server_fd) //监听fd有动静，连接
          {   
            while(1)
            {
           //accept连接
            client_len = sizeof(client_addr);
            int client_fd = accept(server_fd,(struct sockaddr*)&client_addr,&client_len);
            if(client_fd>=0)
            {   
                printf("有新用户连接:%d\n",client_fd);
                //三步，设置成非阻塞，不继承listen_fd的属性；
                int cflags = fcntl(client_fd,F_GETFL);
                fcntl(client_fd,F_SETFL,cflags | O_NONBLOCK);
                //存入map1
                {
                std::lock_guard<std::mutex> lock(mtx);
                map1.emplace(client_fd,Conn{client_fd,{}});
                //注册到epoll
                struct epoll_event cev;
                cev.events = EPOLLIN | EPOLLET; //同理在客户端标记边缘触发ET
                cev.data.fd = client_fd;
                epoll_ctl(epoll_fd,EPOLL_CTL_ADD,client_fd,&cev);
                }
                continue;
            }
            if(errno == EINTR) continue;    //信号打断，重试
            if(errno == EAGAIN || errno == EWOULDBLOCK) //这时候输出完毕了，可以退出
            {
                break;
            }
            break;
           }
          }
          else    //其他的已连接客户端有动静
            {   
                int fd = evs[i].data.fd;
                
                std::lock_guard<std::mutex> lock(mtx);
                auto it = map1.find(fd);
                if(it == map1.end()) continue;  //不认识的fd，跳过
                Conn& conn = it->second;
                
                //1.处理可写，把积压的发了
                if(evs[i].events & EPOLLOUT)
                {
                   ssize_t n =  flush_sendq(conn);
                   if( n==-1 )  //发生错误，需要处理
                   {
                    epoll_ctl(epoll_fd,EPOLL_CTL_DEL,fd,NULL);
                    close(fd);
                    map1.erase(it);
                    continue;
                   }
                   if(conn.sent >= conn.sendq.size())   //队列空了摘掉EPOLLOUT，否则空转CPU
                   {
                    struct epoll_event wev;
                    wev.events = EPOLLIN | EPOLLET;
                    wev.data.fd = fd;
                    epoll_ctl(epoll_fd,EPOLL_CTL_MOD,fd,&wev);
                   }
                }
                //2.处理可读
                if(evs[i].events & EPOLLIN)
               {    
                    printf("已连接的老客户端有新数据\n");
                while(1)
                {   
                //1.查map1,发现是已知的客户端
                int bytes = recv(fd,buffer,sizeof(buffer),0);
                if(bytes>0)
                {   
                    std::string data(buffer,bytes);
                    pool.submit([fd,data]{
                        send_to_all(fd,data.data(),data.size());
                    });
                    continue;
                }
                else if (bytes == 0)
               {
                //对端关闭，break
                epoll_ctl(epoll_fd, EPOLL_CTL_DEL, fd, NULL);   // ① 先摘牌
                close(fd);                                       // ② 再关门
                map1.erase(fd);                                  // ③ 最后抹记录
                printf("epoll_wait调用总次数:%ld\n",wait_count);
                printf("fd %d 已断开\n", fd);
                break;
               }
               //4.出错重试，ENNTR重试，ENGAIN是数据输出完了
                if(errno == EINTR) continue;
                if(errno == EAGAIN || errno == EWOULDBLOCK) break;

                else{//这下真坏了,delete-close-erase;
                    epoll_ctl(epoll_fd, EPOLL_CTL_DEL, fd, NULL);
                    close(fd);
                    map1.erase(fd);
                    break;
                }
                 
             }
                    
            }
 
          }
        }
    }
    //6.关闭socket(四次挥手)
    /*
    close(server_fd);
    return 0;
    */
    return 0;
}  
    
        
   
