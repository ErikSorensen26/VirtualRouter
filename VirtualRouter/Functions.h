// Functions.h

#ifndef FUNCTIONS_H
#define FUNCTIONS_H

#include <iostream>
#include <string>
#include <bitset>
#include <sstream>
#include <iomanip>
#include <fstream>
#include <vector>
#include <cmath>

class Functions {
public:
    static Functions* getInstance();
    
    bool isBinary(const std::string& str);
    bool isHex(const std::string& str);
    bool stringToBool(const std::string& str);
    std::string binToHex(const std::string& binaryStr);
    std::string hexDigitToBin(char hexDigit);
    std::string hexToBin(const std::string& hexStr);
    std::string binToByte(const std::string& binaryData);
    static std::string hexToByte(const std::string& hexBinaryData);
    std::string stringToHex(const std::string& input);
    std::string charToHex(unsigned char byte);
    std::string charToBin(unsigned char byte);
    std::string stringToBin(const std::string& input);
    uint8_t binToDec(const std::string& binary);
    std::vector<std::string> extractWords(const std::string& str);
    void printVector(const std::vector<std::string>& vec);
    std::string lowerCase(std::string str);
    int stringToNum(std::string num);
    std::string byteToHex(const std::vector<uint8_t>& byte_array);
    int hexToNum(const std::string& hexStr);
    std::string intToHex(int num);
    std::string maskToHex(const std::string& mask);
private:
    Functions();
    static Functions* singleton;

public:
    Functions(const Functions&) = delete;
    void operator=(const Functions&) = delete;
};

#endif
