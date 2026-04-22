/* -*- Mode:C++; c-file-style:"gnu"; indent-tabs-mode:nil; -*- */

#include "ospf-app-private.h"
#include "ospf-app-state-serializer.h"

namespace ns3 {
// 定义OSPF应用程序类的PrintLsaTiming方法，用于记录LSA（链路状态通告）的时间信息
void
OspfApp::PrintLsaTiming (uint32_t seqNum, LsaHeader::LsaKey lsaKey, Time time)
{
  // 调用LsaHeader类的静态方法GetKeyString，将序列号(seqNum)和LSA键(lsaKey)组合成字符串表示形式
  // seqNum: LSA的序列号，用于标识LSA的版本
  // lsaKey: LSA的唯一标识键，包含LSA类型和链接ID等信息
  auto str = LsaHeader::GetKeyString (seqNum, lsaKey);

  // 将时间转换为纳秒单位，并将其与LSA字符串一起写入LSA定时日志文件流
  // time.GetNanoSeconds(): 获取时间对象的纳秒数值表示
  // m_lsaTimingLog: 类成员变量，代表LSA定时信息的日志输出流
  // << std::endl: 添加换行符并刷新缓冲区
  m_lsaTimingLog << time.GetNanoSeconds () << "," << str << std::endl;
}

// Import Export
// 导出OSPF配置数据到指定目录下的文件，使用给定的节点名称作为标识
void
OspfApp::ExportOspf (std::filesystem::path dirName, std::string nodeName)
{
  // 调用m_state对象的ExportOspf方法执行实际的导出操作
  // dirName: 目标目录路径，指定导出文件的存储位置
  // nodeName: 节点名称，用于标识导出的OSPF配置属于哪个网络节点
  m_state->ExportOspf (dirName, nodeName);
}
// 导出LSDB（链路状态数据库）内容到指定目录下的文件
void
OspfApp::ExportLsdb (std::filesystem::path dirName, std::string filename)
{
  // 调用m_state对象的ExportLsdb方法执行实际的导出操作
  // dirName: 目标目录路径，指定导出文件的存储位置
  // filename: 输出文件名，指定LSDB数据的文件名
  m_state->ExportLsdb (dirName, filename);
}

// 导出邻居表信息到指定目录下的文件
void
OspfApp::ExportNeighbors (std::filesystem::path dirName, std::string filename)
{
  // 调用m_state对象的ExportNeighbors方法执行实际的导出操作
  // dirName: 目标目录路径，指定导出文件的存储位置
  // filename: 输出文件名，指定邻居表数据的文件名
  m_state->ExportNeighbors (dirName, filename);
}

// 导出元数据信息到指定目录下的文件
void
OspfApp::ExportMetadata (std::filesystem::path dirName, std::string filename)
{
  // 调用m_state对象的ExportMetadata方法执行实际的导出操作
  // dirName: 目标目录路径，指定导出文件的存储位置
  // filename: 输出文件名，指定元数据的文件名
  m_state->ExportMetadata (dirName, filename);
}

// 导出路由前缀信息到指定目录下的文件
void
OspfApp::ExportPrefixes (std::filesystem::path dirName, std::string filename)
{
  // 调用m_state对象的ExportPrefixes方法执行实际的导出操作
  // dirName: 目标目录路径，指定导出文件的存储位置
  // filename: 输出文件名，指定前缀数据的文件名
  m_state->ExportPrefixes (dirName, filename);
}

// 从指定目录下的文件导入OSPF配置数据
void
OspfApp::ImportOspf (std::filesystem::path dirName, std::string nodeName)
{
  // 调用m_state对象的ImportOspf方法执行实际的导入操作
  // dirName: 源目录路径，指定包含OSPF配置文件的位置
  // nodeName: 节点名称，用于标识要导入哪个网络节点的OSPF配置
  m_state->ImportOspf (dirName, nodeName);
}

// 从指定目录下的文件导入LSDB（链路状态数据库）内容
void
OspfApp::ImportLsdb (std::filesystem::path dirName, std::string filename)
{
  // 调用m_state对象的ImportLsdb方法执行实际的导入操作
  // dirName: 源目录路径，指定包含LSDB数据文件的位置
  // filename: 输入文件名，指定要读取的LSDB数据文件名
  m_state->ImportLsdb (dirName, filename);
}
// 从指定目录下的文件导入邻居表信息
void
OspfApp::ImportNeighbors (std::filesystem::path dirName, std::string filename)
{
  // 调用m_state对象的ImportNeighbors方法执行实际的导入操作
  // dirName: 源目录路径，指定包含邻居表数据文件的位置
  // filename: 输入文件名，指定要读取的邻居表数据文件名
  m_state->ImportNeighbors (dirName, filename);
}

// 从指定目录下的文件导入元数据信息
void
OspfApp::ImportMetadata (std::filesystem::path dirName, std::string filename)
{
  // 调用m_state对象的ImportMetadata方法执行实际的导入操作
  // dirName: 源目录路径，指定包含元数据文件的位置
  // filename: 输入文件名，指定要读取的元数据文件名
  m_state->ImportMetadata (dirName, filename);
}

// 从指定目录下的文件导入路由前缀信息
void
OspfApp::ImportPrefixes (std::filesystem::path dirName, std::string filename)
{
  // 调用m_state对象的ImportPrefixes方法执行实际的导入操作
  // dirName: 源目录路径，指定包含前缀数据文件的位置
  // filename: 输入文件名，指定要读取的前缀数据文件名
  m_state->ImportPrefixes (dirName, filename);
}

} // namespace ns3
