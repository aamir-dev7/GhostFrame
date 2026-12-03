#pragma once

#if defined(CE_UNIT_TESTS)
#define CE_SESSION_NAMESPACE L"Local\\CE_UT_"
#define CE_SESSION_CLAIM_NAME L"Local\\CE_UT_GhostFrame_Instance_Mutex"
#elif defined(CE_FLOW_TEST)
#define CE_SESSION_NAMESPACE L"Local\\CE_FG_"
#define CE_SESSION_CLAIM_NAME L"Local\\CE_FG_GhostFrame_Instance_Mutex"
#else
#define CE_SESSION_NAMESPACE L"Local\\CE_"
#define CE_SESSION_CLAIM_NAME L"Local\\GhostFrame_Instance_Mutex"
#endif

#define CE_PRODUCT_SESSION_NAMESPACE L"Local\\CE_"
#define CE_PRODUCT_SESSION_CLAIM_NAME L"Local\\GhostFrame_Instance_Mutex"
