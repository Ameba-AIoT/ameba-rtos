/*
 * Copyright (c) 2024 Realtek Semiconductor Corp.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifdef CONFIG_WHC_HOST_LINUX
#include <whc_host_linux.h>
#else
#include "wifi_api.h"
#endif

//Default table is modified according to Regulatory country list domain code-new format(internal) 20240104-R45.xlsx
const struct rtw_country_code_table country_code_table[] = {
	{{'A', 'R'}, 0x4d, TXPWR_LMT_FCC}, /* 0000 Argentina */
	{{'B', 'O'}, 0x11, TXPWR_LMT_FCC}, /* 0001 Bolivia */
	{{'B', 'R'}, 0x62, TXPWR_LMT_FCC}, /* 0002 Brazil */
	{{'C', 'L'}, 0x76, TXPWR_LMT_CHILE}, /* 0003 Chile */
	{{'M', 'X'}, 0x4d, TXPWR_LMT_MEXICO}, /* 0010 Mexico */
	{{'U', 'S'}, 0x1b, TXPWR_LMT_FCC}, /* 0015 USA */
	{{'U', 'Y'}, 0x30, TXPWR_LMT_FCC}, /* 0016 Uruguay */
	{{'V', 'E'}, 0x30, TXPWR_LMT_FCC}, /* 0017 Venezuela */
	{{'G', 'B'}, 0x0b, TXPWR_LMT_UK}, /* 0049 Great Britain (United Kingdom; England) */
	{{'B', 'H'}, 0x06, TXPWR_LMT_ETSI}, /* 0052 Bahrain */
	{{'E', 'G'}, 0x3c, TXPWR_LMT_ETSI}, /* 0056 Egypt */
	{{'I', 'Q'}, 0x05, TXPWR_LMT_ETSI}, /* 0058 Iraq */
	{{'M', 'A'}, 0x3c, TXPWR_LMT_ETSI}, /* 0068 Morocco */
	{{'N', 'G'}, 0x75, TXPWR_LMT_ETSI}, /* 0071 Nigeria */
	{{'Q', 'A'}, 0x5e, TXPWR_LMT_QATAR}, /* 0073 Qatar */
	{{'R', 'U'}, 0x09, TXPWR_LMT_ETSI}, /* 0075 Russian */
	{{'U', 'A'}, 0x5e, TXPWR_LMT_UKRAINE}, /* 0082 Ukraine */
	{{'C', 'N'}, 0x06, TXPWR_LMT_CN}, /* 0088 China */
	{{'I', 'D'}, 0x5d, TXPWR_LMT_ETSI}, /* 0091 Indonesia */
	{{'K', 'R'}, 0x4b, TXPWR_LMT_KCC}, /* 0092 South Korea */
	{{'M', 'Y'}, 0x07, TXPWR_LMT_ETSI}, /* 0093 Malaysia */
	{{'T', 'W'}, 0x76, TXPWR_LMT_NCC}, /* 0098 Taiwan */
	{{'A', 'U'}, 0x03, TXPWR_LMT_ACMA}, /* 0101 Australia */
	{{'N', 'Z'}, 0x03, TXPWR_LMT_ETSI}, /* 0102 New Zealand */
	{{'C', 'A'}, 0x10, TXPWR_LMT_IC}, /* 0104 Canada */
	{{'J', 'P'}, 0x7d, TXPWR_LMT_MKK}, /* 0105 Japan */
	{{'T', 'N'}, 0x04, TXPWR_LMT_ETSI}, /* 0109 Tunisia */
	{{'A', 'F'}, 0x42, TXPWR_LMT_ETSI}, /* 0110 Afghanistan */
	{{'D', 'Z'}, 0x00, TXPWR_LMT_ETSI}, /* 0111 Algeria */
	{{'A', 'Q'}, 0x26, TXPWR_LMT_ETSI}, /* 0116 Antarctica */
	{{'B', 'Y'}, 0x08, TXPWR_LMT_ETSI}, /* 0122 Belarus */
	{{'B', 'N'}, 0x06, TXPWR_LMT_ETSI}, /* 0131 Brunei */
	{{'C', 'X'}, 0x03, TXPWR_LMT_ACMA}, /* 0140 Christmas Island (Australia) */
	{{'C', 'C'}, 0x03, TXPWR_LMT_ETSI}, /* 0141 Cocos (Keeling) Islands (Australia) */
	{{'C', 'I'}, 0x42, TXPWR_LMT_ETSI}, /* 0146 Cote d'Ivoire */
	{{'H', 'M'}, 0x03, TXPWR_LMT_ACMA}, /* 0171 Heard and McDonald Islands (Australia) */
	{{'M', 'V'}, 0x3c, TXPWR_LMT_ETSI}, /* 0182 Maldives */
	{{'N', 'P'}, 0x06, TXPWR_LMT_ETSI}, /* 0194 Nepal */
	{{'N', 'U'}, 0x03, TXPWR_LMT_ACMA}, /* 0197 Niue */
	{{'N', 'F'}, 0x03, TXPWR_LMT_ACMA}, /* 0198 Norfolk Island (Australia) */
	{{'S', 'R'}, 0x74, TXPWR_LMT_FCC}, /* 0218 Suriname */
	{{'T', 'K'}, 0x03, TXPWR_LMT_ACMA}, /* 0224 Tokelau*/
	{{'T', 'V'}, 0x21, TXPWR_LMT_ETSI}, /* 0228 Tuvalu */
	{{'V', 'U'}, 0x26, TXPWR_LMT_ETSI}, /* 0232 Vanuatu */
	{{'E', 'H'}, 0x3c, TXPWR_LMT_ETSI}, /* 0234 Western Sahara */
	{{'0', '0'}, 0x17, TXPWR_LMT_WW}, /* 0238 World Wide */
};
const u8 country_code_table_num = sizeof(country_code_table) / sizeof(country_code_table[0]);

/* These countries all use the FCC as the regulatory standard
Their channel_paln and pwr_lmt are set in country_code_table_common */
const struct country country_code_FCC[] = {
	{{'C', 'O'}}, /* 0004 Colombia */
	{{'C', 'R'}}, /* 0005 Costa Rica */
	{{'E', 'C'}}, /* 0006 Ecuador */
	{{'S', 'V'}}, /* 0007 El Salvador */
	{{'G', 'T'}}, /* 0008 Guatemala */
	{{'H', 'N'}}, /* 0009 Honduras*/
	{{'N', 'I'}}, /* 0011 Nicaragua */
	{{'P', 'A'}}, /* 0012 Panama */
	{{'P', 'Y'}}, /* 0013 Paraguay */
	{{'P', 'E'}}, /* 0014 Peru */
	{{'P', 'R'}}, /* 0018 Puerto Rico */
	{{'D', 'O'}}, /* 0019 Dominican Republic */
	{{'J', 'M'}}, /* 0106 Jamaica*/
	{{'A', 'N'}}, /* 0107 Netherlands Antilles */
	{{'T', 'T'}}, /* 0108 Trinidad & Tobago */
	{{'A', 'S'}}, /* 0112 American Samoa */
	{{'A', 'G'}}, /* 0117 Antigua & Barbuda */
	{{'A', 'W'}}, /* 0119 Aruba */
	{{'B', 'S'}}, /* 0120 Bahamas */
	{{'B', 'B'}}, /* 0121 Barbados */
	{{'B', 'Z'}}, /* 0123 Belize */
	{{'B', 'M'}}, /* 0125 Bermuda (UK) */
	{{'V', 'G'}}, /* 0130 British Virgin Islands (UK) */
	{{'K', 'Y'}}, /* 0137 Cayman Islands (UK) */
	{{'D', 'M'}}, /* 0148 Dominica */
	{{'F', 'J'}}, /* 0154 Fiji */
	{{'G', 'D'}}, /* 0163 Grenada */
	{{'G', 'U'}}, /* 0165 Guam (USA) */
	{{'G', 'Y'}}, /* 0169 Guyana */
	{{'H', 'T'}}, /* 0170 Haiti */
	{{'M', 'H'}}, /* 0184 Marshall Islands (USA) */
	{{'F', 'M'}}, /* 0189 Micronesia, Federated States of (USA) */
	{{'M', 'P'}}, /* 0199 Northern Mariana Islands (USA) */
	{{'P', 'W'}}, /* 0200 Palau */
	{{'K', 'N'}}, /* 0204 Saint Kitts and Nevis */
	{{'L', 'C'}}, /* 0205 Saint Lucia */
	{{'M', 'F'}}, /* 0206 Saint Martin */
	{{'S', 'X'}}, /* 0207 Sint Marteen */
	{{'V', 'C'}}, /* 0209 Saint Vincent and the Grenadines */
	{{'W', 'S'}}, /* 0210 Samoa */
	{{'S', 'C'}}, /* 0213 Seychelles */
	{{'V', 'I'}}, /* 0230 United States Virgin Islands (USA) */
};

/* These countries all use the ETSI as the regulatory standard
Their channel_paln and pwr_lmt are set in country_code_table_common */
const struct country country_code_ETSI[] = {
	{{'A', 'T'}}, /* 0020 Austria */
	{{'B', 'E'}}, /* 0021 Belgium */
	{{'C', 'Y'}}, /* 0022 Cyprus */
	{{'C', 'Z'}}, /* 0023 Czech Republic*/
	{{'D', 'K'}}, /* 0024 Denmark */
	{{'E', 'E'}}, /* 0025 Estonia */
	{{'F', 'I'}}, /* 0026 Finland */
	{{'F', 'R'}}, /* 0027 France */
	{{'D', 'E'}}, /* 0028 Germany */
	{{'G', 'R'}}, /* 0029 Greece */
	{{'H', 'U'}}, /* 0030 Hungary */
	{{'I', 'S'}}, /* 0031 Iceland */
	{{'I', 'E'}}, /* 0032 Ireland */
	{{'I', 'T'}}, /* 0033 Italy */
	{{'L', 'V'}}, /* 0034 Latvia */
	{{'L', 'I'}}, /* 0035 Liechtenstein */
	{{'L', 'T'}}, /* 0036 Lithuania */
	{{'L', 'U'}}, /* 0037 Luxembourg */
	{{'M', 'T'}}, /* 0038 Malta */
	{{'M', 'C'}}, /* 0039 Monaco */
	{{'N', 'L'}}, /* 0040 Netherlands */
	{{'N', 'O'}}, /* 0041 Norway */
	{{'P', 'L'}}, /* 0042 Poland */
	{{'P', 'T'}}, /* 0043 Portugal */
	{{'S', 'K'}}, /* 0044 Slovakia */
	{{'S', 'I'}}, /* 0045 Slovenia */
	{{'E', 'S'}}, /* 0046 Spain */
	{{'S', 'E'}}, /* 0047 Sweden */
	{{'C', 'H'}}, /* 0048 Switzerland */
	{{'A', 'L'}}, /* 0050 Albania */
	{{'A', 'Z'}}, /* 0051 Azerbaijan */
	{{'B', 'A'}}, /* 0053 Bosnia & Herzegovina */
	{{'B', 'G'}}, /* 0054 Bulgaria */
	{{'H', 'R'}}, /* 0055 Croatia */
	{{'G', 'H'}}, /* 0057 Ghana */
	{{'I', 'L'}}, /* 0059 Israel */
	{{'J', 'O'}}, /* 0060 Jordan */
	{{'K', 'Z'}}, /* 0061 Kazakhstan */
	{{'K', 'E'}}, /* 0062 Kenya */
	{{'K', 'W'}}, /* 0063 Kuwait */
	{{'K', 'G'}}, /* 0064 Kyrgyzstan */
	{{'L', 'B'}}, /* 0065 Lebanon */
	{{'L', 'S'}}, /* 0066 Lesotho */
	{{'M', 'K'}}, /* 0067 Republic of Macedonia (FYROM) */
	{{'M', 'Z'}}, /* 0069 Mozambique */
	{{'N', 'A'}}, /* 0070 Namibia */
	{{'O', 'M'}}, /* 0072 Oman */
	{{'R', 'O'}}, /* 0074 Romania */
	{{'S', 'A'}}, /* 0076 Saudi Arabia */
	{{'R', 'S'}}, /* 0078 Serbia */
	{{'Z', 'A'}}, /* 0080 South Africa */
	{{'T', 'R'}}, /* 0081 Turkey */
	{{'A', 'E'}}, /* 0083 United Arab Emirates */
	{{'Z', 'W'}}, /* 0085 Zimbabwe */
	{{'B', 'D'}}, /* 0086 Bangladesh */
	{{'K', 'H'}}, /* 0087 Cambodia */
	{{'H', 'K'}}, /* 0089 Hong Kong */
	{{'I', 'N'}}, /* 0090 India */
	{{'P', 'K'}}, /* 0094 Pakistan */
	{{'P', 'H'}}, /* 0095 Philippines */
	{{'S', 'G'}}, /* 0096 Singapore */
	{{'L', 'K'}}, /* 0097 Sri Lanka */
	{{'T', 'H'}}, /* 0099 Thailand */
	{{'V', 'N'}}, /* 0100 Vietnam */
	{{'P', 'G'}}, /* 0103 Papua New Guinea */
	{{'A', 'O'}}, /* 0114 Angola */
	{{'A', 'I'}}, /* 0115 Anguilla(UK) */
	{{'A', 'M'}}, /* 0118 Armenia */
	{{'B', 'T'}}, /* 0126 Bhutan */
	{{'B', 'W'}}, /* 0127 Botswana */
	{{'B', 'V'}}, /* 0128 Bouvet Island (Norway) */
	{{'B', 'F'}}, /* 0132 Burkina Faso */
	{{'C', 'M'}}, /* 0135 Cameroon */
	{{'C', 'V'}}, /* 0136 Cape Verde */
	{{'K', 'M'}}, /* 0142 Comoros */
	{{'C', 'G'}}, /* 0143 Congo, Democratic Republic of the. Zaire */
	{{'C', 'D'}}, /* 0144 Congo, Republic of the */
	{{'C', 'K'}}, /* 0145 Cook Islands */
	{{'D', 'J'}}, /* 0147 Djibouti */
	{{'G', 'Q'}}, /* 0149 Equatorial Guinea */
	{{'F', 'K'}}, /* 0152 Falkland Islands (Islas Malvinas) (UK) */
	{{'F', 'O'}}, /* 0153 Faroe Islands (Denmark) */
	{{'G', 'A'}}, /* 0158 Gabon */
	{{'G', 'M'}}, /* 0159 Gambia */
	{{'G', 'E'}}, /* 0160 Georgia */
	{{'G', 'I'}}, /* 0161 Gibraltar (UK) */
	{{'G', 'L'}}, /* 0162 Greenland (Denmark) */
	{{'G', 'P'}}, /* 0164 Guadeloupe (France) */
	{{'G', 'G'}}, /* 0166 Guernsey (UK)*/
	{{'G', 'N'}}, /* 0167 Guinea */
	{{'G', 'W'}}, /* 0168 Guinea-Bissau */
	{{'V', 'A'}}, /* 0172 Holy See (Vatican City) */
	{{'I', 'M'}}, /* 0173 Isle of Man (UK) */
	{{'J', 'E'}}, /* 0174 Jersey (UK) */
	{{'K', 'I'}}, /* 0175 Kiribati */
	{{'L', 'A'}}, /* 0176 Laos */
	{{'L', 'R'}}, /* 0177 Liberia */
	{{'L', 'Y'}}, /* 0178 Libya */
	{{'M', 'O'}}, /* 0179 Macau */
	{{'M', 'G'}}, /* 0180 Madagascar */
	{{'M', 'W'}}, /* 0181 Malawi */
	{{'M', 'L'}}, /* 0183 Mali */
	{{'M', 'R'}}, /* 0186 Mauritania */
	{{'M', 'U'}}, /* 0187 Mauritius */
	{{'Y', 'T'}}, /* 0188 Mayotte (France) */
	{{'M', 'D'}}, /* 0190 Moldova */
	{{'M', 'N'}}, /* 0191 Mongolia */
	{{'N', 'R'}}, /* 0193 Nauru */
	{{'N', 'E'}}, /* 0196 Niger */
	{{'R', 'E'}}, /* 0201 Reunion (France) */
	{{'R', 'W'}}, /* 0202 Rwanda */
	{{'S', 'H'}}, /* 0203 Saint Helena (UK) */
	{{'P', 'M'}}, /* 0208 Saint Pierre and Miquelon (France) */
	{{'S', 'T'}}, /* 0212 Sao Tome and Principe */
	{{'S', 'L'}}, /* 0214 Sierra Leone */
	{{'S', 'J'}}, /* 0219 Svalbard (Norway)*/
	{{'S', 'Z'}}, /* 0220 Swaziland */
	{{'T', 'J'}}, /* 0221 Tajikistan */
	{{'T', 'Z'}}, /* 0222 Tanzania */
	{{'T', 'G'}}, /* 0223 Togo */
	{{'Z', 'M'}}, /* 0235 Zambia */
	{{'P', 'S'}}, /* 0237 Palestine*/
};

/* These countries all use the ETSI as the regulatory standard
Their channel_paln and pwr_lmt are set in country_code_table_common */
const struct country country_code_ETSI2[] = {
	{{'S', 'N'}}, /* 0077 Senegal */
	{{'M', 'E'}}, /* 0079 Montenegro */
	{{'Y', 'E'}}, /* 0084 Yemen */
	{{'A', 'D'}}, /* 0113 Andorra */
	{{'B', 'J'}}, /* 0124 Benin */
	{{'I', 'O'}}, /* 0129 British Indian Ocean Territory (UK) */
	{{'M', 'M'}}, /* 0133 Burma (Myanmar) */
	{{'B', 'I'}}, /* 0134 Burundi */
	{{'C', 'F'}}, /* 0138 Central African Republic */
	{{'T', 'D'}}, /* 0139 Chad */
	{{'E', 'R'}}, /* 0150 Eritrea */
	{{'E', 'T'}}, /* 0151 Ethiopia */
	{{'G', 'F'}}, /* 0155 French Guiana */
	{{'P', 'F'}}, /* 0156 French Polynesia (France) */
	{{'T', 'F'}}, /* 0157 French Southern and Antarctic Lands (FR Southern Territories) */
	{{'M', 'Q'}}, /* 0185 Martinique (France) */
	{{'M', 'S'}}, /* 0192 Montserrat (UK) */
	{{'N', 'C'}}, /* 0195 New Caledonia */
	{{'S', 'M'}}, /* 0211 San Marino */
	{{'S', 'B'}}, /* 0215 Solomon Islands */
	{{'S', 'O'}}, /* 0216 Somalia */
	{{'G', 'S'}}, /* 0217 South Georgia and the Sandwich Islands (UK) */
	{{'T', 'O'}}, /* 0225 Tonga */
	{{'T', 'M'}}, /* 0226 Turkmenistan */
	{{'T', 'C'}}, /* 0227 Turks and Caicos Islands (UK) */
	{{'U', 'G'}}, /* 0229 Uganda */
	{{'U', 'Z'}}, /* 0231 Uzbekistan */
	{{'W', 'F'}}, /* 0233 Wallis and Futuna (France) */
	{{'I', 'R'}}, /* 0236 Iran */
};

const struct country_code_table_common_t country_code_table_common[] = {
	/*Most country have the same power limit and channel plan*/
	{country_code_FCC, 0x76, TXPWR_LMT_FCC, sizeof(country_code_FCC) / sizeof(country_code_FCC[0])},
	{country_code_ETSI, 0x5e, TXPWR_LMT_ETSI, sizeof(country_code_ETSI) / sizeof(country_code_ETSI[0])},
	{country_code_ETSI2, 0x3a, TXPWR_LMT_ETSI, sizeof(country_code_ETSI2) / sizeof(country_code_ETSI2[0])},
};
const u8 country_code_table_common_num = sizeof(country_code_table_common) / sizeof(country_code_table_common[0]);

/* channel plan tables, index is the enum value in ameba_wificfg_common.h */
const struct _RT_CHANNEL_PLAN_MAP	RTW_ChannelPlanMap[RT_CHANNEL_DOMAIN_MAX] = {
	{0x00, RTW_RD_2G_02, RTW_RD_5G_49, TXPWR_LMT_ETSI},
	{0x01, RTW_RD_2G_02, RTW_RD_5G_50, TXPWR_LMT_ETSI},
	{0x02, RTW_RD_2G_03, RTW_RD_5G_07, TXPWR_LMT_ETSI},
	{0x03, RTW_RD_2G_02, RTW_RD_5G_33, TXPWR_LMT_ACMA},
	{0x04, RTW_RD_2G_02, RTW_RD_5G_51, TXPWR_LMT_ETSI},
	{0x05, RTW_RD_2G_02, RTW_RD_5G_06, TXPWR_LMT_ETSI},
	{0x06, RTW_RD_2G_02, RTW_RD_5G_07, TXPWR_LMT_ETSI},
	{0x07, RTW_RD_2G_02, RTW_RD_5G_23, TXPWR_LMT_ETSI},
	{0x08, RTW_RD_2G_02, RTW_RD_5G_21, TXPWR_LMT_ETSI},
	{0x09, RTW_RD_2G_02, RTW_RD_5G_17, TXPWR_LMT_ETSI},
	{0x0A, RTW_RD_2G_NULL, RTW_RD_5G_NULL, TXPWR_LMT_CONST_MAX},
	{0x0B, RTW_RD_2G_02, RTW_RD_5G_22, TXPWR_LMT_ETSI},
	{0x0C, RTW_RD_2G_03, RTW_RD_5G_54, TXPWR_LMT_FCC},
	{0x0D, RTW_RD_2G_04, RTW_RD_5G_14, TXPWR_LMT_MKK},
	{0x0E, RTW_RD_2G_01, RTW_RD_5G_57, TXPWR_LMT_ETSI},
	{0x0F, RTW_RD_2G_01, RTW_RD_5G_58, TXPWR_LMT_ETSI},
	{0x10, RTW_RD_2G_02, RTW_RD_5G_56, TXPWR_LMT_IC},
	{0x11, RTW_RD_2G_02, RTW_RD_5G_59, TXPWR_LMT_FCC},
	{0x12, RTW_RD_2G_02, RTW_RD_5G_60, TXPWR_LMT_ETSI},
	{0x13, RTW_RD_2G_02, RTW_RD_5G_61, TXPWR_LMT_ETSI},
	{0x14, RTW_RD_2G_02, RTW_RD_5G_32, TXPWR_LMT_ETSI},
	{0x15, RTW_RD_2G_02, RTW_RD_5G_09, TXPWR_LMT_ETSI},
	{0x16, RTW_RD_2G_02, RTW_RD_5G_62, TXPWR_LMT_MKK},
	{0x17, RTW_RD_2G_06, RTW_RD_5G_55, TXPWR_LMT_WW},
	{0x18, RTW_RD_2G_02, RTW_RD_5G_07, TXPWR_LMT_FCC},
	{0x19, RTW_RD_2G_02, RTW_RD_5G_52, TXPWR_LMT_IC},
	{0x1A, RTW_RD_2G_NULL, RTW_RD_5G_NULL, TXPWR_LMT_CONST_MAX},
	{0x1B, RTW_RD_2G_02, RTW_RD_5G_52, TXPWR_LMT_FCC},
	{0x1C, RTW_RD_2G_02, RTW_RD_5G_53, TXPWR_LMT_KCC},
	{0x1D, RTW_RD_2G_03, RTW_RD_5G_63, TXPWR_LMT_FCC},
	{0x1E, RTW_RD_2G_03, RTW_RD_5G_52, TXPWR_LMT_FCC},
	{0x1F, RTW_RD_2G_03, RTW_RD_5G_52, TXPWR_LMT_IC},
	{0x20, RTW_RD_2G_01, RTW_RD_5G_NULL, TXPWR_LMT_WW},
	{0x21, RTW_RD_2G_02, RTW_RD_5G_NULL, TXPWR_LMT_ETSI},
	{0x22, RTW_RD_2G_03, RTW_RD_5G_NULL, TXPWR_LMT_FCC},
	{0x23, RTW_RD_2G_04, RTW_RD_5G_NULL, TXPWR_LMT_MKK},
	{0x24, RTW_RD_2G_05, RTW_RD_5G_NULL, TXPWR_LMT_ETSI},
	{0x25, RTW_RD_2G_03, RTW_RD_5G_03, TXPWR_LMT_FCC},
	{0x26, RTW_RD_2G_01, RTW_RD_5G_02, TXPWR_LMT_ETSI},
	{0x27, RTW_RD_2G_04, RTW_RD_5G_02, TXPWR_LMT_MKK},
	{0x28, RTW_RD_2G_01, RTW_RD_5G_05, TXPWR_LMT_KCC},
	{0x29, RTW_RD_2G_01, RTW_RD_5G_06, TXPWR_LMT_FCC},
	{0x2A, RTW_RD_2G_02, RTW_RD_5G_NULL, TXPWR_LMT_FCC},
	{0x2B, RTW_RD_2G_02, RTW_RD_5G_33, TXPWR_LMT_IC},
	{0x2C, RTW_RD_2G_02, RTW_RD_5G_NULL, TXPWR_LMT_MKK},
	{0x2D, RTW_RD_2G_01, RTW_RD_5G_22, TXPWR_LMT_CHILE},
	{0x2E, RTW_RD_2G_03, RTW_RD_5G_37, TXPWR_LMT_WW},
	{0x2F, RTW_RD_2G_01, RTW_RD_5G_38, TXPWR_LMT_CHILE},
	{0x30, RTW_RD_2G_01, RTW_RD_5G_07, TXPWR_LMT_FCC},
	{0x31, RTW_RD_2G_01, RTW_RD_5G_08, TXPWR_LMT_FCC},
	{0x32, RTW_RD_2G_01, RTW_RD_5G_09, TXPWR_LMT_FCC},
	{0x33, RTW_RD_2G_01, RTW_RD_5G_10, TXPWR_LMT_FCC},
	{0x34, RTW_RD_2G_03, RTW_RD_5G_01, TXPWR_LMT_FCC},
	{0x35, RTW_RD_2G_01, RTW_RD_5G_03, TXPWR_LMT_ETSI},
	{0x36, RTW_RD_2G_01, RTW_RD_5G_04, TXPWR_LMT_ETSI},
	{0x37, RTW_RD_2G_04, RTW_RD_5G_10, TXPWR_LMT_MKK},
	{0x38, RTW_RD_2G_04, RTW_RD_5G_11, TXPWR_LMT_MKK},
	{0x39, RTW_RD_2G_03, RTW_RD_5G_12, TXPWR_LMT_NCC},
	{0x3A, RTW_RD_2G_02, RTW_RD_5G_02, TXPWR_LMT_ETSI},
	{0x3B, RTW_RD_2G_02, RTW_RD_5G_01, TXPWR_LMT_ACMA},
	{0x3C, RTW_RD_2G_02, RTW_RD_5G_10, TXPWR_LMT_ETSI},
	{0x3D, RTW_RD_2G_02, RTW_RD_5G_15, TXPWR_LMT_ETSI},
	{0x3E, RTW_RD_2G_02, RTW_RD_5G_03, TXPWR_LMT_KCC},
	{0x3F, RTW_RD_2G_03, RTW_RD_5G_22, TXPWR_LMT_FCC},
	{0x40, RTW_RD_2G_03, RTW_RD_5G_13, TXPWR_LMT_NCC},
	{0x41, RTW_RD_2G_06, RTW_RD_5G_NULL, TXPWR_LMT_WW},
	{0x42, RTW_RD_2G_02, RTW_RD_5G_14, TXPWR_LMT_ETSI},
	{0x43, RTW_RD_2G_03, RTW_RD_5G_06, TXPWR_LMT_FCC},
	{0x44, RTW_RD_2G_03, RTW_RD_5G_09, TXPWR_LMT_NCC},
	{0x45, RTW_RD_2G_01, RTW_RD_5G_01, TXPWR_LMT_ACMA},
	{0x46, RTW_RD_2G_03, RTW_RD_5G_15, TXPWR_LMT_FCC},
	{0x47, RTW_RD_2G_01, RTW_RD_5G_10, TXPWR_LMT_ETSI},
	{0x48, RTW_RD_2G_01, RTW_RD_5G_07, TXPWR_LMT_ETSI},
	{0x49, RTW_RD_2G_01, RTW_RD_5G_06, TXPWR_LMT_ETSI},
	{0x4A, RTW_RD_2G_03, RTW_RD_5G_33, TXPWR_LMT_IC},
	{0x4B, RTW_RD_2G_02, RTW_RD_5G_22, TXPWR_LMT_KCC},
	{0x4C, RTW_RD_2G_03, RTW_RD_5G_28, TXPWR_LMT_FCC},
	{0x4D, RTW_RD_2G_02, RTW_RD_5G_01, TXPWR_LMT_MEXICO},
	{0x4E, RTW_RD_2G_02, RTW_RD_5G_42, TXPWR_LMT_ETSI},
	{0x4F, RTW_RD_2G_NULL, RTW_RD_5G_43, TXPWR_LMT_MKK},
	{0x50, RTW_RD_2G_01, RTW_RD_5G_16, TXPWR_LMT_ETSI},
	{0x51, RTW_RD_2G_01, RTW_RD_5G_09, TXPWR_LMT_ETSI},
	{0x52, RTW_RD_2G_01, RTW_RD_5G_17, TXPWR_LMT_ETSI},
	{0x53, RTW_RD_2G_03, RTW_RD_5G_18, TXPWR_LMT_NCC},
	{0x54, RTW_RD_2G_01, RTW_RD_5G_15, TXPWR_LMT_ETSI},
	{0x55, RTW_RD_2G_03, RTW_RD_5G_01, TXPWR_LMT_FCC},
	{0x56, RTW_RD_2G_01, RTW_RD_5G_19, TXPWR_LMT_ETSI},
	{0x57, RTW_RD_2G_03, RTW_RD_5G_20, TXPWR_LMT_FCC},
	{0x58, RTW_RD_2G_02, RTW_RD_5G_14, TXPWR_LMT_MKK},
	{0x59, RTW_RD_2G_01, RTW_RD_5G_21, TXPWR_LMT_ETSI},
	{0x5A, RTW_RD_2G_NULL, RTW_RD_5G_44, TXPWR_LMT_FCC},
	{0x5B, RTW_RD_2G_NULL, RTW_RD_5G_45, TXPWR_LMT_FCC},
	{0x5C, RTW_RD_2G_NULL, RTW_RD_5G_43, TXPWR_LMT_FCC},
	{0x5D, RTW_RD_2G_02, RTW_RD_5G_08, TXPWR_LMT_ETSI},
	{0x5E, RTW_RD_2G_02, RTW_RD_5G_03, TXPWR_LMT_ETSI},
	{0x5F, RTW_RD_2G_02, RTW_RD_5G_47, TXPWR_LMT_MKK},
	{0x60, RTW_RD_2G_03, RTW_RD_5G_09, TXPWR_LMT_FCC},
	{0x61, RTW_RD_2G_02, RTW_RD_5G_01, TXPWR_LMT_FCC},
	{0x62, RTW_RD_2G_02, RTW_RD_5G_03, TXPWR_LMT_FCC},
	{0x63, RTW_RD_2G_01, RTW_RD_5G_23, TXPWR_LMT_ETSI},
	{0x64, RTW_RD_2G_02, RTW_RD_5G_24, TXPWR_LMT_MKK},
	{0x65, RTW_RD_2G_02, RTW_RD_5G_24, TXPWR_LMT_ETSI},
	{0x66, RTW_RD_2G_03, RTW_RD_5G_27, TXPWR_LMT_FCC},
	{0x67, RTW_RD_2G_03, RTW_RD_5G_25, TXPWR_LMT_FCC},
	{0x68, RTW_RD_2G_02, RTW_RD_5G_27, TXPWR_LMT_FCC},
	{0x69, RTW_RD_2G_02, RTW_RD_5G_25, TXPWR_LMT_FCC},
	{0x6A, RTW_RD_2G_02, RTW_RD_5G_25, TXPWR_LMT_ETSI},
	{0x6B, RTW_RD_2G_01, RTW_RD_5G_29, TXPWR_LMT_FCC},
	{0x6C, RTW_RD_2G_01, RTW_RD_5G_26, TXPWR_LMT_FCC},
	{0x6D, RTW_RD_2G_02, RTW_RD_5G_28, TXPWR_LMT_FCC},
	{0x6E, RTW_RD_2G_01, RTW_RD_5G_25, TXPWR_LMT_FCC},
	{0x6F, RTW_RD_2G_NULL, RTW_RD_5G_06, TXPWR_LMT_ETSI},
	{0x70, RTW_RD_2G_NULL, RTW_RD_5G_30, TXPWR_LMT_ETSI},
	{0x71, RTW_RD_2G_NULL, RTW_RD_5G_25, TXPWR_LMT_ETSI},
	{0x72, RTW_RD_2G_NULL, RTW_RD_5G_31, TXPWR_LMT_ETSI},
	{0x73, RTW_RD_2G_01, RTW_RD_5G_01, TXPWR_LMT_FCC},
	{0x74, RTW_RD_2G_02, RTW_RD_5G_19, TXPWR_LMT_FCC},
	{0x75, RTW_RD_2G_01, RTW_RD_5G_32, TXPWR_LMT_ETSI},
	{0x76, RTW_RD_2G_02, RTW_RD_5G_22, TXPWR_LMT_FCC},
	{0x77, RTW_RD_2G_01, RTW_RD_5G_34, TXPWR_LMT_ETSI},
	{0x78, RTW_RD_2G_03, RTW_RD_5G_35, TXPWR_LMT_FCC},
	{0x79, RTW_RD_2G_02, RTW_RD_5G_02, TXPWR_LMT_MKK},
	{0x7A, RTW_RD_2G_02, RTW_RD_5G_28, TXPWR_LMT_ETSI},
	{0x7B, RTW_RD_2G_02, RTW_RD_5G_46, TXPWR_LMT_ETSI},
	{0x7C, RTW_RD_2G_02, RTW_RD_5G_47, TXPWR_LMT_ETSI},
	{0x7D, RTW_RD_2G_04, RTW_RD_5G_48, TXPWR_LMT_MKK},
	{0x7E, RTW_RD_2G_02, RTW_RD_5G_48, TXPWR_LMT_MKK},
	{0x7F, RTW_RD_2G_07, RTW_RD_5G_55, TXPWR_LMT_WW},
	{0x80, RTW_RD_2G_02, RTW_RD_5G_03, TXPWR_LMT_BR},
	{0x81, RTW_RD_2G_03, RTW_RD_5G_68, TXPWR_LMT_IC},
};

const struct channel_set_bitmap_with_size	RTW_ChannelPlanBitmap2G[RT_CHANNEL_DOMAIN_2G_MAX] = {
	{{0, 0}, 0},							//RTW_RD_2G_NULL
	{{0x3ffe, 0x3000}, 13},		//RTW_RD_2G_01
	{{0x3ffe, 0}, 13},		//RTW_RD_2G_02
	{{0x0ffe, 0}, 11},			//RTW_RD_2G_03
	{{0x7ffe, 0}, 14},		//RTW_RD_2G_04
	{{0x3c00, 0}, 4},						//RTW_RD_2G_05
	{{0x7ffe, 0x7000}, 14},		//RTW_RD_2G_06
	{{0x3ffe, 0}, 13},		//RTW_RD_2G_07
	{{0x7ffe, 0x4000}, 14},		//RTW_RD_2G_08
};

const struct channel_set_bitmap_with_size	RTW_ChannelPlanBitmap5G[RT_CHANNEL_DOMAIN_5G_MAX][3] = {
	{{{0x0000, 0x0000}, 0}, {{0x0000, 0x0000}, 0}, {{0x0000, 0x0000}, 0}}, //5G_00
	{{{0x00ff, 0x00f0}, 8}, {{0x071f, 0x071f}, 8}, {{0x001f, 0x0000}, 5}}, //5G_01   US, Canada, Australia, New Zealand  Mexico
	{{{0x00ff, 0x00f0}, 8}, {{0x07ff, 0x07ff}, 11}, {{0x0000, 0x0000}, 0}}, //5G_02  Europe, Japan
	{{{0x00ff, 0x00f0}, 8}, {{0x07ff, 0x07ff}, 11}, {{0x001f, 0x0000}, 5}}, //5G_03  Australia, New Zealand, US Korea
	{{{0x00ff, 0x00f0}, 8}, {{0x01ff, 0x01ff}, 9}, {{0x001f, 0x0000}, 5}}, //5G_04  Russia
	{{{0x00ff, 0x00f0}, 8}, {{0x007f, 0x007f}, 7}, {{0x000f, 0x0000}, 4}}, //5G_05  Korea
	{{{0x000f, 0x0000}, 4}, {{0x0000, 0x0000}, 0}, {{0x001f, 0x0000}, 5}}, //5G_06  FCC w/o DFS Channels, Jordan
	{{{0x00ff, 0x00f0}, 8}, {{0x0000, 0x0000}, 0}, {{0x001f, 0x0000}, 5}}, //5G_07  Bolivia, Chile, El Salvador, Venezuela  China
	{{{0x00ff, 0x00f0}, 8}, {{0x0000, 0x0000}, 0}, {{0x000f, 0x0000}, 4}}, //5G_08  Venezuela, Indonesia
	{{{0x0000, 0x0000}, 0}, {{0x0000, 0x0000}, 0}, {{0x001f, 0x0000}, 5}}, //5G_09  China, Taiwan w/o DFS, Qatar
	{{{0x00ff, 0x00f0}, 8}, {{0x0000, 0x0000}, 0}, {{0x0000, 0x0000}, 0}}, //5G_10  Japan (W52, W53) Israel, Bahrain, Egypt, India, China,
	{{{0x0000, 0x0000}, 0}, {{0x07ff, 0x07ff}, 11}, {{0x0000, 0x0000}, 0}}, //5G_11   Japan (W56)
	{{{0x00e0, 0x00e0}, 3}, {{0x071f, 0x071f}, 8}, {{0x001f, 0x0000}, 5}}, //5G_12  Taiwan
	{{{0x00e0, 0x00e0}, 3}, {{0x0000, 0x0000}, 0}, {{0x001f, 0x0000}, 5}}, //5G_13   Taiwan, Band2, Band4
	{{{0x000f, 0x0000}, 4}, {{0x0000, 0x0000}, 0}, {{0x0000, 0x0000}, 0}}, //5G_14  Europe, Japan (W52), w/o DFS, Band1 only
	{{{0x0000, 0x0000}, 0}, {{0x0000, 0x0000}, 0}, {{0x000f, 0x0000}, 4}}, //5G_15  Latin America, Indonesia
	{{{0x0000, 0x0000}, 0}, {{0x07ff, 0x0000}, 11}, {{0x0000, 0x0000}, 0}}, //5G_16  Lebanon
	{{{0x00ff, 0x00f0}, 8}, {{0x0700, 0x0700}, 3}, {{0x001f, 0x0000}, 5}}, //5G_17    Russia
	{{{0x00f0, 0x00f0}, 4}, {{0x071f, 0x071f}, 8}, {{0x001f, 0x0000}, 5}}, //5G_18   Taiwan
	{{{0x00ff, 0x00f0}, 8}, {{0x071f, 0x071f}, 8}, {{0x0000, 0x0000}, 0}}, //5G_19   ETSI, FCC
	{{{0x00ff, 0x00f0}, 8}, {{0x071f, 0x071f}, 8}, {{0x000f, 0x0000}, 4}}, //5G_20  Argentina
	{{{0x00ff, 0x00f0}, 8}, {{0x0700, 0x0700}, 3}, {{0x0000, 0x0000}, 0}}, //5G_21  Russia
	{{{0x00ff, 0x00f0}, 8}, {{0x0fff, 0x0fff}, 12}, {{0x001f, 0x0000}, 5}}, //5G_22   US (include Ch144), Chile, Korea  (2018 Dec 05 New standard, include ch144)
	{{{0x00ff, 0x00f0}, 8}, {{0x00ff, 0x00ff}, 8}, {{0x001f, 0x0000}, 5}}, //5G_23   Malaysia
	{{{0x00ff, 0x00f0}, 8}, {{0x07ff, 0x07ff}, 11}, {{0x001f, 0x001f}, 5}}, //5G_24  Japan, Europe
	{{{0x00ff, 0x00f0}, 8}, {{0x07ff, 0x07ff}, 11}, {{0x001f, 0x0000}, 5}}, //5G_25  Europe, FCC
	{{{0x00ff, 0x00ff}, 8}, {{0x07ff, 0x07ff}, 11}, {{0x001f, 0x0000}, 5}}, //5G_26   FCC
	{{{0x00ff, 0x00f0}, 8}, {{0x071f, 0x071f}, 8}, {{0x001f, 0x0000}, 5}}, //5G_27   FCC w/o Weather radar (w/o Ch120~Ch128)
	{{{0x00ff, 0x00f0}, 8}, {{0x0000, 0x0000}, 0}, {{0x001f, 0x0000}, 5}}, //5G_28  FCC w/o Band3 China
	{{{0x00ff, 0x00ff}, 8}, {{0x0000, 0x0000}, 0}, {{0x001f, 0x0000}, 5}}, //5G_29  FCC w/o Band3
	{{{0x000f, 0x000f}, 4}, {{0x0000, 0x0000}, 0}, {{0x001f, 0x001f}, 5}}, //5G_30  ETSI w/o DFS Band2&3
	{{{0x00ff, 0x00ff}, 8}, {{0x07ff, 0x07ff}, 11}, {{0x001f, 0x001f}, 5}}, //5G_31  Europe
	{{{0x00f0, 0x00f0}, 4}, {{0x0000, 0x0000}, 0}, {{0x001f, 0x0000}, 5}}, //5G_32  Europe
	{{{0x00ff, 0x00f0}, 8}, {{0x0f1f, 0x0f1f}, 9}, {{0x001f, 0x0000}, 5}}, //5G_33  Canada (w/o Weather radar) (w/o Ch120~Ch128, include Ch144)
	{{{0x0000, 0x0000}, 0}, {{0x071f, 0x071f}, 8}, {{0x001f, 0x0000}, 5}}, //5G_34 Australia, New Zealand (w/o Weather radar) (w/o Ch120~Ch128)
	{{{0x0000, 0x0000}, 0}, {{0x071f, 0x071f}, 8}, {{0x0000, 0x0000}, 0}}, //5G_35
	{{{0x00ff, 0x00ff}, 8}, {{0x0fff, 0x0fff}, 12}, {{0x001f, 0x001f}, 5}}, //5G_36 5G Worldwide (include Ch144)
	{{{0x00ff, 0x00ff}, 8}, {{0x0000, 0x0000}, 0}, {{0x0000, 0x0000}, 0}}, //5G_37  5G Worldwide Band1&2
	{{{0x00f0, 0x00f0}, 4}, {{0x0fff, 0x0fff}, 12}, {{0x0000, 0x0000}, 0}}, //5G_38  Chile (Band2,Band3)
	{{{0x00ff, 0x00ff}, 8}, {{0x00ff, 0x00ff}, 8}, {{0x001f, 0x001f}, 5}}, //5G_39  Japan
	{{{0x00ff, 0x00ff}, 8}, {{0x071f, 0x071f}, 8}, {{0x001f, 0x0000}, 5}}, //5G_40  Japan
	{{{0x00ff, 0x00f0}, 8}, {{0x07ff, 0x07ff}, 11}, {{0x001f, 0x001f}, 5}}, //5G_41  Japan
	{{{0x00ff, 0x00ff}, 8}, {{0x07ff, 0x07ff}, 11}, {{0x001f, 0x001f}, 5}}, //5G_42  Europe
	{{{0x00ff, 0x00ff}, 8}, {{0x06ff, 0x06ff}, 10}, {{0x001f, 0x001f}, 5}}, //5G_43  Japan, FCC
	{{{0x00ff, 0x00ff}, 8}, {{0x071f, 0x071f}, 8}, {{0x001f, 0x001f}, 5}}, //5G_44  FCC
	{{{0x00ff, 0x00ff}, 8}, {{0x0000, 0x0000}, 0}, {{0x001f, 0x001f}, 5}}, //5G_45  FCC w/o Band3
	{{{0x00ff, 0x00f0}, 8}, {{0x0000, 0x0000}, 0}, {{0x000f, 0x0000}, 4}}, //5G_46  Indonesia
	{{{0x00ff, 0x00f0}, 8}, {{0x07ff, 0x07ff}, 11}, {{0x0000, 0x0000}, 0}}, //5G_47  Japan, Singapore
	{{{0x00ff, 0x00f0}, 8}, {{0x0fff, 0x0fff}, 12}, {{0x0000, 0x0000}, 0}}, //5G_48   Japan
	{{{0x00ff, 0x00f0}, 8}, {{0x01ff, 0x01ff}, 9}, {{0x0000, 0x0000}, 0}}, //5G_49
	{{{0x00ff, 0x00f0}, 8}, {{0x0f00, 0x0f00}, 4}, {{0x001f, 0x0000}, 5}}, //5G_50  Russia
	{{{0x00ff, 0x00f0}, 8}, {{0x001f, 0x001f}, 5}, {{0x0000, 0x0000}, 0}}, //5G_51  Tunisia
	{{{0x00ff, 0x00f0}, 8}, {{0x0fff, 0x0fff}, 12}, {{0x00ff, 0x0000}, 8}}, //5G_52  US (include Ch144) (2018 Dec 05 New standard, include ch144) Add FCC 5.9G Channel
	{{{0x00ff, 0x00f0}, 8}, {{0x000f, 0x000f}, 4}, {{0x001f, 0x0000}, 5}}, //5G_53  Korea
	{{{0x000f, 0x0000}, 4}, {{0x0000, 0x0000}, 0}, {{0x000f, 0x0000}, 4}}, //5G_54
	{{{0x00ff, 0x00ff}, 8}, {{0x0fff, 0x0fff}, 12}, {{0x00ff, 0x00ff}, 8}}, //5G_55  5G Worldwide (include Ch144 and FCC 5.9G) Band2&3 w/i DFS for AP mode.
	{{{0x00ff, 0x00f0}, 8}, {{0x0f1f, 0x0f1f}, 9}, {{0x00ff, 0x0000}, 8}}, //5G_56  Canada (w/o Weather radar) (w/o Ch120~Ch128, include Ch144) Add Canada 5.9G Channel
	{{{0x00ff, 0x00ff}, 8}, {{0x0fff, 0x0fff}, 12}, {{0x001f, 0x001f}, 5}}, //5G_57  Europe
	{{{0x00ff, 0x00ff}, 8}, {{0x0700, 0x0700}, 3}, {{0x001f, 0x001f}, 5}}, //5G_58  Russia
	{{{0x00f0, 0x00f0}, 4}, {{0x0000, 0x0000}, 0}, {{0x001f, 0x0000}, 5}}, //5G_59  Bolivia
	{{{0x00ff, 0x00f0}, 8}, {{0x07ff, 0x07ff}, 11}, {{0x007f, 0x0000}, 7}}, //5G_60  ETSI (include ch169/ch173)
	{{{0x00ff, 0x00f0}, 8}, {{0x00ff, 0x00ff}, 8}, {{0x007f, 0x0000}, 7}}, //5G_61  Malaysia(include ch169/ch173)
	{{{0x00ff, 0x00f0}, 8}, {{0x0fff, 0x0fff}, 12}, {{0x0000, 0x0000}, 0}}, //5G_62
	{{{0x00ff, 0x00ff}, 8}, {{0x061f, 0x061f}, 7}, {{0x001f, 0x001f}, 5}}, //5G_63
	{{{0x00ff, 0x00ff}, 8}, {{0x0fff, 0x0fff}, 12}, {{0x00ff, 0x00e0}, 8}}, //5G_64
	{{{0x00ff, 0x00ff}, 8}, {{0x0000, 0x0000},  0}, {{0x001f, 0x0000}, 5}}, //5G_65
	{{{0x00ff, 0x00ff}, 8}, {{0x0fff, 0x0fff}, 12}, {{0x007f, 0x0060}, 7}}, //5G_66
	{{{0x00ff, 0x00ff}, 8}, {{0x07ff, 0x07ff}, 11}, {{0x007f, 0x0060}, 7}}, //5G_67
	{{{0x00f0, 0x00f0}, 4}, {{0x07ff, 0x07ff}, 11}, {{0x001f, 0x0000}, 5}}, //5G_68
};

const u8 rtw_channelplan_dfsflag_5g[RT_CHANNEL_DOMAIN_5G_MAX] = {
	0,  // RTW_RD_5G_00
	DFS_5G_BAND2 | DFS_5G_BAND3, // RTW_RD_5G_01
	DFS_5G_BAND2 | DFS_5G_BAND3, // RTW_RD_5G_02
	DFS_5G_BAND2 | DFS_5G_BAND3, // RTW_RD_5G_03
	DFS_5G_BAND2 | DFS_5G_BAND3, // RTW_RD_5G_04
	DFS_5G_BAND2 | DFS_5G_BAND3, // RTW_RD_5G_05
	0, // RTW_RD_5G_06
	DFS_5G_BAND2, // RTW_RD_5G_07
	DFS_5G_BAND2, // RTW_RD_5G_08
	0, // RTW_RD_5G_09
	DFS_5G_BAND2, // RTW_RD_5G_10
	DFS_5G_BAND3, // RTW_RD_5G_11
	DFS_5G_BAND2 | DFS_5G_BAND3, // RTW_RD_5G_12
	DFS_5G_BAND2, // RTW_RD_5G_13
	0, // RTW_RD_5G_14
	0, // RTW_RD_5G_15
	0, // RTW_RD_5G_16
	DFS_5G_BAND2 | DFS_5G_BAND3, // RTW_RD_5G_17
	DFS_5G_BAND2 | DFS_5G_BAND3, // RTW_RD_5G_18
	DFS_5G_BAND2 | DFS_5G_BAND3, // RTW_RD_5G_19
	DFS_5G_BAND2 | DFS_5G_BAND3, // RTW_RD_5G_20
	DFS_5G_BAND2 | DFS_5G_BAND3, // RTW_RD_5G_21
	DFS_5G_BAND2 | DFS_5G_BAND3, // RTW_RD_5G_22
	DFS_5G_BAND2 | DFS_5G_BAND3, // RTW_RD_5G_23
	0, // RTW_RD_5G_24
	0, // RTW_RD_5G_25
	0, // RTW_RD_5G_26
	0, // RTW_RD_5G_27
	0, // RTW_RD_5G_28
	0, // RTW_RD_5G_29
	0, // RTW_RD_5G_30
	0, // RTW_RD_5G_31
	DFS_5G_BAND2, // RTW_RD_5G_32
	DFS_5G_BAND2 | DFS_5G_BAND3, // RTW_RD_5G_33
	DFS_5G_BAND3, // RTW_RD_5G_34
	DFS_5G_BAND3, // RTW_RD_5G_35
	DFS_5G_BAND2 | DFS_5G_BAND3, // RTW_RD_5G_36
	0, // RTW_RD_5G_37
	DFS_5G_BAND2 | DFS_5G_BAND3, // RTW_RD_5G_38
	DFS_5G_BAND2 | DFS_5G_BAND3 | DFS_5G_BAND4, // RTW_RD_5G_39
	DFS_5G_BAND2 | DFS_5G_BAND3, // RTW_RD_5G_40
	DFS_5G_BAND2 | DFS_5G_BAND3, // RTW_RD_5G_41
	DFS_5G_BAND2 | DFS_5G_BAND3, // RTW_RD_5G_42
	0, // RTW_RD_5G_43
	0, // RTW_RD_5G_44
	0, // RTW_RD_5G_45
	0, // RTW_RD_5G_46
	0, // RTW_RD_5G_47
	DFS_5G_BAND2 | DFS_5G_BAND3, // RTW_RD_5G_48
	DFS_5G_BAND2 | DFS_5G_BAND3, // RTW_RD_5G_49
	DFS_5G_BAND2 | DFS_5G_BAND3, // RTW_RD_5G_50
	DFS_5G_BAND2 | DFS_5G_BAND3, // RTW_RD_5G_51
	DFS_5G_BAND2 | DFS_5G_BAND3, // RTW_RD_5G_52
	DFS_5G_BAND2 | DFS_5G_BAND3, // RTW_RD_5G_53
	0, // RTW_RD_5G_54
	DFS_5G_BAND2 | DFS_5G_BAND3, // RTW_RD_5G_55
	DFS_5G_BAND2 | DFS_5G_BAND3, // RTW_RD_5G_56
	0, // RTW_RD_5G_57
	0, // RTW_RD_5G_58
	DFS_5G_BAND2, // RTW_RD_5G_59
	DFS_5G_BAND2 | DFS_5G_BAND3, // RTW_RD_5G_60
	DFS_5G_BAND2 | DFS_5G_BAND3, // RTW_RD_5G_61
	0, // RTW_RD_5G_62
	0, // RTW_RD_5G_63
	0, // RTW_RD_5G_64
	0, // RTW_RD_5G_65
	0, // RTW_RD_5G_66
	0, // RTW_RD_5G_67
	DFS_5G_BAND2 | DFS_5G_BAND3, // RTW_RD_5G_68
};
