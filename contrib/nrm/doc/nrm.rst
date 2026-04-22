网络资源管理模块 (NRM)
===================

.. include:: replace.txt
.. highlight:: cpp

.. heading hierarchy:
   ------------- Chapter
   ************* Section (#.#)
   ============= Subsection (#.#.#)
   ############# Paragraph (no number)

网络资源管理模块概述
***************

本模块实现了网络资源管理相关功能，用于在卫星通信网络中对QoS需求进行描述和处理。

模块设计
***************

网络资源管理模块主要包括以下组件：

* QoS流需求定义：提供QoS需求参数的定义和管理
* 网络资源管理辅助类：提供创建和管理QoS流需求的方法
* 标准5QI映射表：将5G QoS标识符映射到具体的QoS参数

QoS流需求定义
=============

QoS流需求定义主要通过``QosFlowRequirement``类实现，该类具有以下核心属性：

* 流ID：唯一标识QoS流
* 用户ID：关联QoS流的用户
* 5QI：5G QoS标识符
* ARP：分配和保留优先级
* GFBR：保证比特率
* MFBR：最大比特率
* 数据包延迟预算
* 数据包误码率

网络资源管理辅助类
=============

网络资源管理辅助类``NrmHelper``提供了以下功能：

* 创建QoS流需求
* 从标准5QI值创建QoS流需求
* 为多个用户生成QoS需求

使用示例
***************

以下示例展示如何使用NRM模块创建QoS流需求：

.. code-block:: cpp

  // 创建NRM辅助类
  Ptr<NrmHelper> nrmHelper = CreateObject<NrmHelper>();
  
  // 为用户创建QoS流，参数为：5QI值、流ID、用户ID
  Ptr<QosFlowRequirement> qosReq = nrmHelper->CreateQosFlowFromStandard5Qi(9, 1001, 5);
  
  // 打印QoS流需求信息
  nrmHelper->PrintQosFlowRequirement(qosReq);

API文档
***************

QosFlowRequirement类
=============

.. cpp:class:: QosFlowRequirement

   QoS流需求定义类，用于描述QoS流的各项参数。

   .. cpp:function:: void SetFlowId(uint32_t flowId)
   
      设置QoS流ID
      
      :param flowId: QoS流ID

   .. cpp:function:: uint32_t GetFlowId(void) const
   
      获取QoS流ID
      
      :returns: QoS流ID

   .. cpp:function:: void SetUserId(uint32_t userId)
   
      设置用户ID
      
      :param userId: 用户ID

   .. cpp:function:: uint32_t GetUserId(void) const
   
      获取用户ID
      
      :returns: 用户ID

   .. cpp:function:: void Set5Qi(uint8_t fiveQi)
   
      设置5QI值
      
      :param fiveQi: 5G QoS标识符(5QI)

   .. cpp:function:: uint8_t Get5Qi(void) const
   
      获取5QI值
      
      :returns: 5G QoS标识符(5QI)

NrmHelper类
=============

.. cpp:class:: NrmHelper

   网络资源管理辅助类，提供QoS流需求的创建和管理方法。

   .. cpp:function:: Ptr<QosFlowRequirement> CreateQosFlowFromStandard5Qi(uint8_t fiveQi, uint32_t flowId, uint32_t userId)
   
      从5QI值创建QoS流需求
      
      :param fiveQi: 5G QoS标识符(5QI)
      :param flowId: QoS流ID
      :param userId: 用户ID
      :returns: QoS流需求指针

   .. cpp:function:: void PrintQosFlowRequirement(Ptr<QosFlowRequirement> qosReq)
   
      打印QoS流需求信息
      
      :param qosReq: QoS流需求指针

验证
***************

``nrm-test-suite.cc``文件包含了对NRM模块功能的基本验证，测试包括：

* QosFlowRequirement基本功能测试
* NrmHelper创建QoS流的功能测试

要运行测试，可使用以下命令：

.. code-block:: bash

   ./ns3 test nrm

参考资料
***************

* 3GPP TS 23.501：5G系统架构
* 3GPP TS 23.203：策略和计费控制架构 