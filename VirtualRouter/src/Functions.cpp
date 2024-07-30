#include <Functions.h>

Functions* Functions::singleton = nullptr;

Functions::Functions() {}

Functions* Functions::getInstance() {
    if (singleton == nullptr) {
        singleton = new Functions();
    }
    return singleton;
}

bool Functions::isBinary(const std::string& str) {
    if (str.empty()) {
        return false;
    }
    for (char c : str) {
        if (c != '0' && c != '1') {
            return false;
        }
    }
    return true;
}

std::string Functions::binToHex(const std::string& binaryStr) {
    if (binaryStr.empty()) {return "";}
    std::stringstream ss;
    std::string paddedBinaryStr = binaryStr;
    int padLength = 4 - (binaryStr.length() % 4);
    if (padLength != 4) {
        paddedBinaryStr = std::string(padLength, '0') + binaryStr;
    }
    for (size_t i = 0; i < paddedBinaryStr.length(); i += 4) {
        std::string fourBits = paddedBinaryStr.substr(i, 4);
        ss << std::hex << std::uppercase << std::bitset<4>(fourBits).to_ulong();
    }
    return ss.str();
}

bool Functions::isHex(const std::string& str) {
    if (str.empty()) {
        return false;
    }
    for (char c : str) {
        if (!std::isxdigit(c)) {
            return false;
        }
    }
    return true;
}

std::string Functions::hexDigitToBin(char hexDigit) {
    switch (hexDigit) {
        case '0': return "0000";
        case '1': return "0001";
        case '2': return "0010";
        case '3': return "0011";
        case '4': return "0100";
        case '5': return "0101";
        case '6': return "0110";
        case '7': return "0111";
        case '8': return "1000";
        case '9': return "1001";
        case 'A': case 'a': return "1010";
        case 'B': case 'b': return "1011";
        case 'C': case 'c': return "1100";
        case 'D': case 'd': return "1101";
        case 'E': case 'e': return "1110";
        case 'F': case 'f': return "1111";
        default: return "";
    }
}

std::string Functions::hexToBin(const std::string& hexStr) {
    if (hexStr.empty()) {return "";}
    std::string binaryStr;
    for (char hexDigit : hexStr) {
        std::string binStr = hexDigitToBin(hexDigit);
        if (binStr.empty()) {
            std::cerr << "Invalid hexadecimal digit: " << hexDigit << std::endl;
            return "";
        }
        binaryStr += binStr;
    }
    return binaryStr;
}

bool Functions::stringToBool(const std::string& str) {
    if (str.empty()) {return false;}
    if (str == "1") {
        return true;
    }
    if (str == "0") {
        return false;
    }
    return false;
}

std::string Functions::binToByte(const std::string& binaryData) {
    if (binaryData.empty()) {return "";}
    std::string byteString;
    for (size_t i = 0; i < binaryData.length(); i += 8) {
        std::string byteStringBinary = binaryData.substr(i, 8);
        unsigned char byteValue = 0;
        for (size_t j = 0; j < 8; ++j) {
            byteValue = (byteValue << 1) | (byteStringBinary[j] - '0');
        }
        byteString += static_cast<char>(byteValue);
    }
    return byteString;
}

std::string Functions::hexToByte(const std::string& hexBinaryData) {
    if (hexBinaryData.empty()) {
        return "";
    }
    
    std::string byteString;
    size_t length = hexBinaryData.length();
    
    if (length % 2 != 0) {
        std::cerr << "Error: Hexadecimal string length must be even." << std::endl;
        return byteString;
    }
    
    byteString.reserve(length / 2);  // Reserve space to avoid multiple allocations
    
    for (size_t i = 0; i < length; i += 2) {
        std::string byteStr = hexBinaryData.substr(i, 2);
        unsigned char byte = static_cast<unsigned char>(std::stoi(byteStr, nullptr, 16));
        byteString.push_back(byte);
    }
    
    return byteString;
}

std::string Functions::byteToHex(const std::string& input) {
    if (input.empty()) {return "";}
    std::stringstream ss;
    for (size_t i = 0; i < input.length(); ++i) {
        ss << charToHex(static_cast<unsigned char>(input[i]));
    }
    return ss.str();
}

std::string Functions::charToHex(unsigned char byte) {
    std::stringstream ss;
    ss << std::hex << std::setw(2) << std::setfill('0') << static_cast<int>(byte);
    return ss.str();
}

std::string Functions::charToBin(unsigned char byte) {
    std::bitset<8> bits(byte);
    return bits.to_string();
}

std::string Functions::byteToBin(const std::string& input) {
    if (input.empty()) {return "";}
    std::stringstream ss;
    for (size_t i = 0; i < input.length(); ++i) {
        ss << charToBin(static_cast<unsigned char>(input[i]));
    }
    return ss.str();
}

uint8_t Functions::binToDec(const std::string& binary) {
    int decimal = 0;
    int length = binary.length();
    for (int i = 0; i < length; ++i) {
        if (binary[length - 1 - i] == '1') {
            decimal += pow(2, i);
        }
    }
    return decimal;
}

void Functions::printVector(const std::vector<std::string>& vec) {
    for (const auto& element : vec) {
        std::cout << element << std::endl;
    }
}

std::string Functions::lowerCase(std::string str) {
    if (str.empty()) {return "";}
    std::string normalize;
    for (char c : str) {
		if (isspace(c) || c == '\t') {
			normalize += c;
		}
		else {
			normalize += tolower(c);
		}
	}
    return normalize;
}

int Functions::stringToNum(std::string num) {
    int number;
#ifdef _WIN32
    sscanf_s(num.c_str(), "%d", &number);
#else
    sscanf(num.c_str(), "%d", &number);
#endif
    return number;
}

std::string Functions::byteArrayToHex(const std::vector<uint8_t>& byte_array) {
    if (byte_array.empty()) {return "";}
    std::stringstream hex_stream;
    for (auto byte : byte_array) {
        hex_stream << std::setw(2) << std::setfill('0') << std::hex << static_cast<int>(byte);
    }
    return hex_stream.str();
}

int Functions::hexToNum(const std::string& hexStr) {
    int decimalValue;
    std::stringstream ss;

    ss << std::hex << hexStr;
    ss >> decimalValue;

    return decimalValue;
}

std::string Functions::intToHex(int num) {
    std::stringstream ss;
    ss << std::hex << std::uppercase << std::setw(2) << std::setfill('0') << num;
    return ss.str();
}

std::string Functions::maskToHex(const std::string& mask) {
int oct1, oct2, oct3, oct4;
#ifdef _WIN32
	sscanf_s(mask.c_str(), "%d.%d.%d.%d", &oct1, &oct2, &oct3, &oct4);
#else
	sscanf(mask.c_str(), "%d.%d.%d.%d", &oct1, &oct2, &oct3, &oct4);
#endif
    std::string newmask = intToHex(oct1) + intToHex(oct2) + intToHex(oct3) + intToHex(oct4);
    return newmask;
}

std::string Functions::getIPAddress(const std::string& ip) {
    std::string address{};
    for (size_t i = 0; i < ip.length(); ++i) {
        address += "." + std::to_string(hexToNum(charToHex(ip[i])));
    }
    return address.substr(1);
}

std::string Functions::boolToString(bool bol) {
    if (bol) {
        return "1";
    } else {
        return "0";
    }
}