/*
*   Copyright (C) 2016,2018,2020,2025,2026 by Jonathan Naylor G4KLX
*
*   This program is free software; you can redistribute it and/or modify
*   it under the terms of the GNU General Public License as published by
*   the Free Software Foundation; either version 2 of the License, or
*   (at your option) any later version.
*
*   This program is distributed in the hope that it will be useful,
*   but WITHOUT ANY WARRANTY; without even the implied warranty of
*   MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
*   GNU General Public License for more details.
*
*   You should have received a copy of the GNU General Public License
*   along with this program; if not, write to the Free Software
*   Foundation, Inc., 675 Mass Ave, Cambridge, MA 02139, USA.
*/

#include "Reflectors.h"
#include "Log.h"

#include <fstream>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <functional>
#include <cstdio>
#include <cassert>
#include <cstring>
#include <cctype>

CReflectors::CReflectors(const std::string& hostsFile1, const std::string& hostsFile2, unsigned int reloadTime) :
m_hostsFile1(hostsFile1),
m_hostsFile2(hostsFile2),
m_parrotAddress(),
m_parrotPort(0U),
m_p252dmrAddress(),
m_p252dmrPort(0U),
m_reflectors(),
m_timer(1000U, reloadTime * 60U)
{
	if (reloadTime > 0U)
		m_timer.start();
}

CReflectors::~CReflectors()
{
	remove();
}

void CReflectors::setParrot(const std::string& address, unsigned short port)
{
	m_parrotAddress = address;
	m_parrotPort    = port;
}

void CReflectors::setP252DMR(const std::string& address, unsigned short port)
{
	m_p252dmrAddress = address;
	m_p252dmrPort    = port;
}

bool CReflectors::load()
{
	// Clear out the old reflector list
	remove();

	bool ret = parseJSON(m_hostsFile1);
	if (!ret)
		return false;

	parseHosts(m_hostsFile2);

	size_t size = m_reflectors.size();
	LogInfo("Loaded %u P25 reflectors", size);

	// Add the Parrot entry
	if (m_parrotPort > 0U) {
		sockaddr_storage addr;
		unsigned int addrLen;
		if (CUDPSocket::lookup(m_parrotAddress, m_parrotPort, addr, addrLen) == 0) {
			CP25Reflector* refl = new CP25Reflector;
			refl->m_id           = 10U;
			refl->IPv4.m_addr    = addr;
			refl->IPv4.m_addrLen = addrLen;
			refl->IPv6.m_addrLen = 0U;
			m_reflectors.push_back(refl);
			LogInfo("Loaded P25 parrot (TG%u)", refl->m_id);
		} else {
			LogWarning("Unable to resolve the address of the Parrot");
		}
	}

	// Add the P252DMR entry
	if (m_p252dmrPort > 0U) {
		sockaddr_storage addr;
		unsigned int addrLen;
		if (CUDPSocket::lookup(m_p252dmrAddress, m_p252dmrPort, addr, addrLen) == 0) {
			CP25Reflector* refl = new CP25Reflector;
			refl->m_id           = 20U;
			refl->IPv4.m_addr    = addr;
			refl->IPv4.m_addrLen = addrLen;
			refl->IPv6.m_addrLen = 0U;
			m_reflectors.push_back(refl);
			LogInfo("Loaded P252DMR (TG%u)", refl->m_id);
		} else {
			LogWarning("Unable to resolve the address of P252DMR");
		}
	}

	size = m_reflectors.size();
	if (size == 0U)
		return false;

	return true;
}

CP25Reflector* CReflectors::find(unsigned int id)
{
	for (std::vector<CP25Reflector*>::iterator it = m_reflectors.begin(); it != m_reflectors.end(); ++it) {
		if (id == (*it)->m_id)
			return *it;
	}

	return nullptr;
}

bool CReflectors::clock(unsigned int ms)
{
	m_timer.clock(ms);

	if (m_timer.isRunning() && m_timer.hasExpired()) {
		bool ret = load();
		m_timer.start();
		return ret;
	}

	return false;
}

void CReflectors::remove()
{
	for (std::vector<CP25Reflector*>::iterator it = m_reflectors.begin(); it != m_reflectors.end(); ++it)
		delete* it;

	m_reflectors.clear();
}

bool CReflectors::parseJSON(const std::string& fileName)
{
	try {
		std::fstream file(fileName);

		nlohmann::json data = nlohmann::json::parse(file);

		// DVRef's reflector list has the reflectors under "data"
		if (data.contains("data"))
			data = data["data"];

		bool hasData = data["reflectors"].is_array();
		if (!hasData)
			throw;

		nlohmann::json::array_t hosts = data["reflectors"];
		for (const auto& it : hosts) {
			unsigned int tg = it["designator"];
			if (tg > 0xFFFFU) {
				LogWarning("P25 Talkgroups can only be 16 bits. %u is too large", tg);
				continue;
			}

			unsigned short port = it["port"];

			sockaddr_storage addr_v4    = sockaddr_storage();
			unsigned int     addrLen_v4 = 0U;

			bool isNull = it["ipv4"].is_null();
			if (!isNull) {
				std::string ipv4 = it["ipv4"];
				if (!CUDPSocket::lookup(ipv4, port, addr_v4, addrLen_v4) == 0) {
					LogWarning("Unable to resolve the address of %s", ipv4.c_str());
					addrLen_v4 = 0U;
				}
			}

			sockaddr_storage addr_v6    = sockaddr_storage();
			unsigned int     addrLen_v6 = 0U;

			isNull = it["ipv6"].is_null();
			if (!isNull) {
				std::string ipv6 = it["ipv6"];
				if (!CUDPSocket::lookup(ipv6, port, addr_v6, addrLen_v6) == 0) {
					LogWarning("Unable to resolve the address of %s", ipv6.c_str());
					addrLen_v6 = 0U;
				}
			}

			if ((addrLen_v4 > 0U) || (addrLen_v6 > 0U)) {
				CP25Reflector* refl = new CP25Reflector;
				refl->m_id           = tg;
				refl->IPv4.m_addr    = addr_v4;
				refl->IPv4.m_addrLen = addrLen_v4;
				refl->IPv6.m_addr    = addr_v6;
				refl->IPv6.m_addrLen = addrLen_v6;
				m_reflectors.push_back(refl);
			}
		}
	}
	catch (...) {
		LogError("Unable to load/parse file %s", fileName.c_str());
		return false;
	}

	return true;
}

bool CReflectors::parseHosts(const std::string& fileName)
{
	FILE* fp = ::fopen(fileName.c_str(), "rt");
	if (fp == nullptr) {
		LogWarning("Unable to open the Hosts file %s", fileName.c_str());
		return false;
	}

	char buffer[100U];
	while (::fgets(buffer, 100U, fp) != nullptr) {
		if (buffer[0U] == '#')
			continue;

		char* p1 = ::strtok(buffer, " \t\r\n");
		char* p2 = ::strtok(nullptr, " \t\r\n");
		char* p3 = ::strtok(nullptr, " \t\r\n");

		if (p1 == nullptr || p2 == nullptr || p3 == nullptr)
			continue;

		unsigned short tg   = (unsigned short)::atoi(p1);
		std::string host    = std::string(p2);
		unsigned short port = (unsigned short)::atoi(p3);

		if (tg > 0xFFFFU) {
			LogWarning("P25 Talkgroups can only be 16 bits. %u is too large", tg);
			continue;
		}

		struct addrinfo hints;
		::memset(&hints, 0, sizeof(hints));
		hints.ai_family   = AF_UNSPEC;
		hints.ai_socktype = SOCK_DGRAM;
		hints.ai_flags    = AI_NUMERICSERV;

		std::string portstr  = std::to_string(port);
		struct addrinfo* res = nullptr;

		if (::getaddrinfo(host.c_str(), portstr.c_str(), &hints, &res) == 0) {
			sockaddr_storage addr_v4    = sockaddr_storage();
			unsigned int     addrLen_v4 = 0U;
			sockaddr_storage addr_v6    = sockaddr_storage();
			unsigned int     addrLen_v6 = 0U;

			for (struct addrinfo* rp = res; rp != nullptr; rp = rp->ai_next) {
				if ((rp->ai_family == AF_INET) && (addrLen_v4 == 0U)) {
					addrLen_v4 = (unsigned int)rp->ai_addrlen;
					::memcpy(&addr_v4, rp->ai_addr, addrLen_v4);
				} else if ((rp->ai_family == AF_INET6) && (addrLen_v6 == 0U)) {
					addrLen_v6 = (unsigned int)rp->ai_addrlen;
					::memcpy(&addr_v6, rp->ai_addr, addrLen_v6);
				}
			}

			::freeaddrinfo(res);

			if ((addrLen_v4 > 0U) || (addrLen_v6 > 0U)) {
				CP25Reflector* refl = new CP25Reflector;
				refl->m_id           = tg;
				refl->IPv4.m_addr    = addr_v4;
				refl->IPv4.m_addrLen = addrLen_v4;
				refl->IPv6.m_addr    = addr_v6;
				refl->IPv6.m_addrLen = addrLen_v6;
				m_reflectors.push_back(refl);
			} else {
				LogWarning("Unknown address family for %s", host.c_str());
			}
		} else {
			LogWarning("Unable to resolve the address of %s", host.c_str());
		}
	}

	::fclose(fp);

	return true;
}
