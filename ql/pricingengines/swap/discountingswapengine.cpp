/* -*- mode: c++; tab-width: 4; indent-tabs-mode: nil; c-basic-offset: 4 -*- */

/*
 Copyright (C) 2007, 2009 StatPro Italia srl
 Copyright (C) 2011 Ferdinando Ametrano

 This file is part of QuantLib, a free-software/open-source library
 for financial quantitative analysts and developers - http://quantlib.org/

 QuantLib is free software: you can redistribute it and/or modify it
 under the terms of the QuantLib license.  You should have received a
 copy of the license along with this program; if not, please email
 <quantlib-dev@lists.sf.net>. The license is also available online at
 <https://www.quantlib.org/license.shtml>.

 This program is distributed in the hope that it will be useful, but WITHOUT
 ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS
 FOR A PARTICULAR PURPOSE.  See the license for more details.
*/

#include <ql/cashflows/cashflows.hpp>
#include <ql/pricingengines/swap/discountingswapengine.hpp>
#include <ql/utilities/dataformatters.hpp>
#include <ql/optional.hpp>
#include <utility>

namespace QuantLib {

    DiscountingSwapEngine::DiscountingSwapEngine(
        Handle<YieldTermStructure> discountCurve,
        const ext::optional<bool>& includeSettlementDateFlows,
        std::variant<std::monostate, Date, Period> settlementDate,
        std::variant<std::monostate, Date, Period> npvDate,
        const Calendar& settlementCalendar,
        const Handle<Quote>& npvFxConversion)
    : discountCurve_(std::move(discountCurve)),
      includeSettlementDateFlows_(includeSettlementDateFlows),
      settlementDate_(std::move(settlementDate)), npvDate_(std::move(npvDate)),
      settlementCalendar_(settlementCalendar), npvFxConversion_(npvFxConversion) {
        registerWith(discountCurve_);
        registerWith(npvFxConversion_);
    }

    namespace {
        template <class... Ts>
        struct overloaded : Ts... {
            using Ts::operator()...;
        };
        template <class... Ts>
        overloaded(Ts...) -> overloaded<Ts...>;
        void setDate(Date& d,
                     const std::variant<std::monostate, Date, Period>& p,
                     const Date& ref,
                     const Calendar& cal,
                     const std::string& s) {
            std::visit(
                overloaded{
                    [&d, &ref](const std::monostate&) { d = ref; },
                    [&d, &ref, &s](const Date& p) {
                        d = p == Date() ? ref : p;
                        QL_REQUIRE(d >= ref, s + " (" << d
                                                      << ") before discount curve reference date ("
                                                      << ref << ")");
                    },
                    [&d, &ref, &cal, &s](const Period& p) {
                        d = cal.empty() ? ref + p : cal.advance(ref, p);
                        QL_REQUIRE(d >= ref, s + " (" << d
                                                      << ") before discount curve reference date ("
                                                      << ref << ")");
                    }},
                p);
        }
    } // namespace

    void DiscountingSwapEngine::calculate() const {
        QL_REQUIRE(!discountCurve_.empty(),
                   "discounting term structure handle is empty");

        results_.value = 0.0;
        results_.errorEstimate = Null<Real>();

        Date refDate = discountCurve_->referenceDate();

        Date settlementDate;

        setDate(settlementDate, settlementDate_, refDate, settlementCalendar_, "settlement date");
        setDate(results_.valuationDate, npvDate_, refDate, settlementCalendar_, "npv date");

        results_.npvDateDiscount = discountCurve_->discount(results_.valuationDate);

        Size n = arguments_.legs.size();
        results_.legNPV.resize(n);
        results_.legBPS.resize(n);
        results_.startDiscounts.resize(n);
        results_.endDiscounts.resize(n);

        bool includeRefDateFlows = includeSettlementDateFlows_ ? // NOLINT(readability-implicit-bool-conversion)
                                       *includeSettlementDateFlows_ :
                                       Settings::instance().includeReferenceDateEvents();

        for (Size i=0; i<n; ++i) {
            try {
                const YieldTermStructure& discount_ref = **discountCurve_;
                std::tie(results_.legNPV[i], results_.legBPS[i]) =
                    CashFlows::npvbps(arguments_.legs[i],
                                      discount_ref,
                                      includeRefDateFlows,
                                      settlementDate,
                                      results_.valuationDate);
                results_.legNPV[i] *= arguments_.payer[i];
                results_.legBPS[i] *= arguments_.payer[i];

                if (!arguments_.legs[i].empty()) {
                    Date d1 = CashFlows::startDate(arguments_.legs[i]);
                    if (d1>=refDate)
                        results_.startDiscounts[i] = discountCurve_->discount(d1);
                    else
                        results_.startDiscounts[i] = Null<DiscountFactor>();

                    Date d2 = CashFlows::maturityDate(arguments_.legs[i]);
                    if (d2>=refDate)
                        results_.endDiscounts[i] = discountCurve_->discount(d2);
                    else
                        results_.endDiscounts[i] = Null<DiscountFactor>();
                } else {
                    results_.startDiscounts[i] = Null<DiscountFactor>();
                    results_.endDiscounts[i] = Null<DiscountFactor>();
                }

            } catch (std::exception &e) {
                QL_FAIL(io::ordinal(i+1) << " leg: " << e.what());
            }
            results_.value += results_.legNPV[i];
        }
        if (!npvFxConversion_.empty()) {
            results_.value *= npvFxConversion_->value();
            for (Size i = 0; i < n; ++i) {
                results_.legNPV[i] *= npvFxConversion_->value();
                results_.legBPS[i] *= npvFxConversion_->value();
            }
        }
    }
}
