---
name: project-arch
description: "HFT subsystems bootcamp — system architecture, data flow, group assignments"
metadata: 
  node_type: memory
  type: project
  originSessionId: 3ac056e3-4f68-4073-86c8-bb9908a1527e
---

Single-process trading firm node. One UDP recv loop, single thread, one venue, one strategy.

**Group assignments:**
- Group 1: FeedHandler (sushant's group)
- Group 2: Strategy logic inside StrategyEngine
- Group 3: SmartOrderRouter
- Group 4: RiskGateway
- Group 5: IExecutionListener plumbing (fills back to StrategyEngine/SOR)

**Data flow:**
Exchange ITCH UDP → FeedHandler → IMarketDataSink (StrategyEngine) → ISmartOrderRouter (SOR) → IVenueClient (TcpVenueClient) → RiskGateway → TCP to exchange

**Why:** [[project-market-data]]
