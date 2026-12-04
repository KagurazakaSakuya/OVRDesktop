#include "../src/AdministratorInput.h"
#include <iostream>
#include <string_view>
#include <cwchar>
int wmain(int argc,wchar_t** argv) {
    if(argc==4 && std::wstring_view(argv[1])==L"--input-helper-fixture") {
        wchar_t* end=nullptr;
        const auto parent=wcstoul(argv[2],&end,10);
        if(!parent || !end || *end) return 2;
        return runInputHelper(DWORD(parent),argv[3],true);
    }
    try { return inputHelperSelfTest(); }
    catch(const std::exception& error) { std::cerr << "FAIL: " << error.what() << '\n'; return 1; }
}
