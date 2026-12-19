# RTMP chunk 复习

12-19

把 rtmp_chunk.cpp 从头过了一遍，中间问了一堆问题，按顺序记下来。

## 那几个字段是啥

一开始我把 timestamp 当成增量了，搞反了。tsField 才是刚从字节里读出来的那个字段——可能是绝对值（fmt=0），可能是增量（fmt=1/2），也可能是 0xFFFFFF 这个特殊值。timestamp 是最后算出来的绝对时间，要用的就是它。

messageLength 是这条消息的数据长度，不是文件长度。
messageTypeId 是类型，1 SetChunkSize，8 音频，9 视频，18 onMetaData，20 命令。
messageStreamId 是"属于哪条 NetStream"，不是类型。平时基本用不上，命令消息是 0，音视频是 1。
payload 是攒数据用的，一条消息可能切成几十块，一块块拼进来。

## NetStream

RTMP 里"流"有三层。一条 TCP 连接是一个 NetConnection，上面可以开多条 NetStream，每条有自己的 id（createStream 返回的，1、2、3…）。messageStreamId 就是消息头里写的"我属于哪条 NetStream"。

csid 和它不是一回事。csid 是传输层的分块通道号，用来把交织的 chunk 拼回消息。ffmpeg 里 2 网络控制、3 系统命令、4 音频、6 视频、8 源命令。

## be24 / be32 / le32

就是把几个字节拼成一个整数。be 大端，le 小端，后面的数字是字节数。

全协议只有两个地方是小端：messageStreamId 和 csid 扩展。其他都是大端。

每个字节都要先 cast 成 uint32_t 再移。因为 p[0] 是 unsigned char，在表达式里会提升成 int（有符号），0xFF<<24 就溢出了。

## csid 不是只有 0 和 1

我一开始以为 6 位字段只能取 0 和 1。不是。0 和 1 是转义码，意思是"后面还有"。

低 6 位 0 → 再读 1 字节，真值 = 读到的 + 64
低 6 位 1 → 再读 2 字节，真值 = 读到的 + 64
低 6 位 2~63 → 直接就是 csid

所以 csid 范围是 2~65599。

## fmt 从哪看

fmt = b0 >> 6，取最高两位。csid = b0 & 0x3F，取低 6 位。

0x02 = 0000 0010 → 高两位 00 → fmt=0，低 6 位 000010 → csid=2
0x43 = 0100 0011 → fmt=1，csid=3
0xC3 = 1100 0011 → fmt=3，csid=3

& 是掩码：0x3F = 0011 1111，低 6 位和 1 与一下保留，高 2 位和 0 与一下清零。

进制那块纠结了半天。0x3F、63、0011 1111 是同一个数。CPU 里存的都是二进制，printf 打印的时候才变成十进制字符。运算本身跟进制没关系。

## csid 扩展那两行

if(!readN(f,ext,csid+1)) break;
csid = (ext[0] | (ext[1] << 8)) + 64;

第一行 csid+1 就是字节数（0 读 1 字节，1 读 2 字节）。ext 初始化成 {0,0}，只读 1 字节时 ext[1] 还是 0。

第二行是小端拼法，相当于手写的 le16。+64 是因为 2~63 被直接编码占了，扩展编码从 64 开始，不重叠。

## fmt 四种

fmt=0 读 11 字节：ts(3) + len(3) + type(1) + streamId(4)
fmt=1 读 7 字节：ts(3) + len(3) + type(1)，streamId 继承
fmt=2 读 3 字节：ts(3)，其他全继承
fmt=3 读 0 字节，全继承

11 字节里 h[0..2] 是 ts，h[3..5] 是 len，h[6] 是 type，h[7..10] 是 streamId（小端）。
le32(h+7) 读的是 h[7] 到 h[10] 四个字节。

## 扩展时间戳

3 字节最大 0xFFFFFF = 16777215 毫秒，大概 4.66 小时，超过就不够用了。

所以约定：3 字节字段正好等于 0xFFFFFF 时，它不是时间戳，后面再读 4 字节才是真值。

忘了写这段的话，0xFFFFFF 会当成真值打出来，就是 16777215，实际是 16777216（sample 里的 #5）。

## 算时间戳

if(fmt == 0) st.timestamp = tsValue;
else if(isNew) st.timestamp += tsValue;

fmt=0 是绝对值直接赋值，其他是增量要加。这里不是二选一，条件都不满足就什么都不做。

isNew 看 payload 空不空。空 = 新消息，非空 = 续块。续块不能加增量，不然一条消息切 4 块，时间戳会被加 4 次。

我一开始想成"同一种流不加"，其实不是，是"同一条消息的续块不加"。同一个 csid 上的下一条新消息照样要加。

时间戳也不是解析速度，是媒体时间，单位毫秒，表示这一帧什么时候该显示。而且按帧不按块，一帧切成 4 块，4 块共用一个时间戳。

## tmp 和 payload

std::vector<char> tmp(take);
readN(f, reinterpret_cast<unsigned char*>(tmp.data()), take);
st.payload.insert(st.payload.end(), tmp.begin(), tmp.end());

tmp 是这一轮的临时中转，读完就扔。payload 是跨轮攒数据的。

clear 不是每轮都做，是拼满才做（在 if 里面）。每轮清的话多块消息永远拼不满。

## 拼满之后

++msgCount 数的是消息条数，不是循环轮数。

if(st.messageTypeId == 1 && st.payload.size() >= 4) chunkSize = be32(...);

type 1 是 SetChunkSize，payload 里就是 4 字节大端的新 chunkSize。>=4 是防越界。
上面 min(need, chunkSize) 用的是当前值，这条读完了要改，后面的块才会用新大小。
必须写在 clear 之前，clear 之后 data() 是空的。

"对方已经在用 64 发了"——对方就是发送方。SetChunkSize 是发送方说"我接下来按 64 切"，我们不改的话还按 128 读，多读的字节就是下一块的头，游标就跑偏了。

## 这程序是接收方

不是推流端。sample.bin 是推流端发出来的字节，我们只是读。

分块是发送方做的，我们按同样的尺寸读回来。

核心逻辑和 ffmpeg 的 rtmp_packet_read_one_chunk 一样；简化的部分是：从文件读而不是 socket、一次读不到就 break、跳过握手、不处理流控、不解析 AMF0。

协议是对称的，发送方切块的规则和接收方拼块的规则是同一套，所以这段看懂了，两边都会了。
