/*
 * Copyright (C) 2026 Valentin Liu
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 *      http://www.apache.org/licenses/LICENSE-2.0
 */

#include "modem/ModemBackend.h"

#include "common/Log.h"
#include "modem/quectel/QuectelBackend.h"

namespace quectel
{
namespace modem
{

std::unique_ptr<ModemBackend>
createModemBackend (const ::quectel::Config &config)
{
	if (config.backend.empty () || config.backend == "quectel")
		{
			return std::make_unique<quectel::QuectelBackend> (
				config);
		}
	QLOGE ("unknown radio backend '%s', falling back to quectel",
	       config.backend.c_str ());
	return std::make_unique<quectel::QuectelBackend> (config);
}

} // namespace modem
} // namespace quectel
