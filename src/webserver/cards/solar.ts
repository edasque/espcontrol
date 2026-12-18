import {
    cardContractAllowInSubpage,
    cardContractCardLabel,
    cardContractDefaultConfig,
    cardContractDomains,
    cardContractHidden,
    cardContractPickerKey,
} from "../generated/card_contract";
import {
    configOptionEnabled,
    configOptionValue,
    setConfigOptionValue,
} from "../model/config_primitives";
import type { CardRegistry, CardUiServices } from "../application/card_registry";
import type { ControlsFieldsFeature } from "../application/controls_fields";

// Solar card: energy overview that stores mode + six sensor entities in its
// options string (mode=live,production=sensor.x,...). The main entity field
// stays empty; everything lives in `options`.

// Abbreviated option keys to stay within the 255-char config limit. Long
// keys are accepted on read for migration of existing configs.
const SOLAR_KEY_SHORT: Readonly<Record<string, string>> = {
    mode: "m", production: "p", consumption: "c", net: "n",
    battery: "b", from_grid: "fg", to_grid: "tg", invert_production: "inv",
    max_power: "mp",
};

const SOLAR_ENTITY_FIELDS: ReadonlyArray<{ key: string; label: string }> = [
    { key: "production", label: "Production" },
    { key: "consumption", label: "Consumption" },
    { key: "net", label: "Net Production" },
    { key: "battery", label: "Battery" },
    { key: "from_grid", label: "From Grid" },
    { key: "to_grid", label: "To Grid" },
];

export function registerSolarCardTypes(registry: CardRegistry, fields: ControlsFieldsFeature, cardUi: CardUiServices): void {
    const { cardBadgeLabelHtml, cardSensorPreviewHtml, renderCardSegmentControl, renderCardOptionToggle } = fields;
    const { renderPreview } = cardUi;

    const SOLAR_CARD_METADATA: any = {
        modeSegment: {
            label: "Mode",
            options: [
                ["live", "Live"],
                ["today", "Today"],
                ["flow", "Flow"],
            ],
        },
        invertProduction: {
            label: "Invert Production",
            idSuffix: "solar-invert-production",
            checked: function (b: any) {
                const enabled = (name: string) => {
                    const value = configOptionValue(b.options, name);
                    return configOptionEnabled(b.options, name) || (value !== "" && value !== "0");
                };
                return enabled("invert_production") || enabled("inv");
            },
            onChange: function (b: any, helpers: any, checked: any) {
                b.options = setConfigOptionValue(b.options, "invert_production", checked ? "1" : "");
                if (!checked) b.options = setConfigOptionValue(b.options, "inv", "");
                helpers.saveField("options", b.options);
                renderPreview();
            },
        },
        preview: {
            badge: "solar-power",
        },
    };

    // Solar cards store entity IDs without the "sensor." domain prefix.
    function solarEntityToStorage(v: any): string {
        return String(v || "").replace(/^sensor\./, "");
    }
    function solarEntityFromStorage(v: any): string {
        if (!v) return "";
        return String(v).indexOf(".") === -1 ? "sensor." + v : String(v);
    }

    // Read a solar option, trying short key first then long key (migration).
    function solarRead(opts: any, key: string): string {
        const shortKey = SOLAR_KEY_SHORT[key] || key;
        let value = configOptionValue(opts, shortKey);
        if (!value) value = configOptionValue(opts, key);
        return value;
    }

    function getSolarMode(b: any): string {
        const mode = solarRead(b && b.options, "mode");
        if (mode === "today") return "today";
        if (mode === "flow") return "flow";
        return "live";
    }

    function getSolarEntityOption(b: any, key: string): string {
        return solarEntityFromStorage(solarRead(b && b.options, key));
    }

    function setSolarEntityOption(b: any, key: string, value: any): string {
        if (!b) return "";
        const shortKey = SOLAR_KEY_SHORT[key] || key;
        b.options = setConfigOptionValue(b.options, key, "");
        b.options = setConfigOptionValue(b.options, shortKey, solarEntityToStorage(value));
        return b.options;
    }

    function getSolarOption(b: any, key: string): string {
        return solarRead(b && b.options, key);
    }

    function setSolarOption(b: any, key: string, value: any): string {
        if (!b) return "";
        const shortKey = SOLAR_KEY_SHORT[key] || key;
        b.options = setConfigOptionValue(b.options, key, "");
        b.options = setConfigOptionValue(b.options, shortKey, value);
        return b.options;
    }

    function normalizeSolarConfig(b: any): void {
        if (!b) return;
        b.entity = "";
        b.sensor = "";
        b.unit = "";
        b.precision = "";
        if (!b.icon || b.icon === "Auto") b.icon = "Solar Power";
        if (!configOptionValue(b.options, "mode") && !configOptionValue(b.options, "m")) {
            setSolarOption(b, "mode", "live");
        }
    }

    registry.register("solar", {
        label: function () { return cardContractCardLabel("solar"); },
        allowInSubpage: function () { return cardContractAllowInSubpage("solar"); },
        pickerKey: function () { return cardContractPickerKey("solar"); },
        hidden: function () { return cardContractHidden("solar"); },
        hideLabel: true,
        labelPlaceholder: "e.g. Solar",
        defaultConfig: function () { return cardContractDefaultConfig("solar"); },
        cardMetadata: SOLAR_CARD_METADATA,
        normalizeConfig: normalizeSolarConfig,
        onSelect: function (b: any) {
            b.label = "Solar";
            b.icon_on = "Auto";
            b.options = "";
            normalizeSolarConfig(b);
        },
        renderSettings: function (panel: any, b: any, _slot: any, helpers: any) {
            b.sensor = "";
            b.unit = "";
            b.precision = "";

            // Mode: option-bound segment control.
            renderCardSegmentControl(panel, b, helpers, {
                segment: Object.assign({}, SOLAR_CARD_METADATA.modeSegment, {
                    value: function () { return getSolarMode(b); },
                    onSelect: function (button: any, cardHelpers: any, value: any) {
                        const newMode = value === "today" ? "today" : value === "flow" ? "flow" : "live";
                        setSolarOption(button, "mode", newMode);
                        cardHelpers.saveField("options", button.options);
                        renderPreview();
                    },
                }),
            });

            // Six entity autocomplete fields, each bound to an option key.
            const domains = cardContractDomains("solar");
            SOLAR_ENTITY_FIELDS.forEach(function (spec) {
                const inputId = helpers.idPrefix + "solar-" + spec.key;
                const input = helpers.entityInput(
                    inputId,
                    getSolarEntityOption(b, spec.key),
                    "e.g. sensor.solar_" + spec.key,
                    domains,
                );
                const field = helpers.fieldWithControl(spec.label, inputId, input);
                function commit() {
                    const current = getSolarEntityOption(b, spec.key);
                    if (current === input.value) return;
                    setSolarEntityOption(b, spec.key, input.value);
                    helpers.saveField("options", b.options);
                    renderPreview();
                }
                input.addEventListener("change", commit);
                input.addEventListener("blur", commit);
                input.addEventListener("keydown", function (e: any) {
                    if (e.key === "Enter") { commit(); input.blur(); }
                });
                panel.appendChild(field);
            });

            // Max Power (kW) — Flow mode only. Used by the Flow diagram's Solar
            // node to show production as a % of rated max output instead of
            // always rendering a full circle.
            if (getSolarMode(b) === "flow") {
                const mpId = helpers.idPrefix + "solar-max-power";
                const mpInput = document.createElement("input");
                mpInput.type = "number";
                mpInput.className = "sp-input";
                mpInput.id = mpId;
                mpInput.min = "0";
                mpInput.step = "0.1";
                mpInput.placeholder = "e.g. 8.5";
                mpInput.value = getSolarOption(b, "max_power");
                const mpField = helpers.fieldWithControl("Max Power (kW)", mpId, mpInput);
                function commitMaxPower() {
                    const current = getSolarOption(b, "max_power");
                    if (current === mpInput.value) return;
                    setSolarOption(b, "max_power", mpInput.value);
                    helpers.saveField("options", b.options);
                    renderPreview();
                }
                mpInput.addEventListener("change", commitMaxPower);
                mpInput.addEventListener("blur", commitMaxPower);
                mpInput.addEventListener("keydown", function (e: any) {
                    if (e.key === "Enter") { commitMaxPower(); mpInput.blur(); }
                });
                panel.appendChild(mpField);
            }

            // Invert Production toggle — shown only when a production entity is set.
            if (getSolarEntityOption(b, "production")) {
                renderCardOptionToggle(panel, b, helpers, SOLAR_CARD_METADATA.invertProduction);
            }
        },
        renderPreview: function (b: any, helpers: any) {
            if (getSolarMode(b) === "flow") {
                return {
                    buttonClass: "sp-solar-card",
                    iconHtml: (
                        '<svg viewBox="0 0 60 60" width="36" height="36" style="overflow:visible">' +
                        '<circle cx="30" cy="10" r="9" fill="none" stroke="#f59e0b" stroke-width="2.5"/>' +
                        '<circle cx="50" cy="30" r="9" fill="none" stroke="#3b82f6" stroke-width="2.5"/>' +
                        '<circle cx="30" cy="50" r="9" fill="none" stroke="#22c55e" stroke-width="2.5"/>' +
                        '<circle cx="10" cy="30" r="9" fill="none" stroke="#8b5cf6" stroke-width="2.5"/>' +
                        '<line x1="30" y1="19" x2="30" y2="41" stroke="#f59e0b" stroke-width="1.5" opacity="0.5"/>' +
                        '<line x1="19" y1="30" x2="41" y2="30" stroke="#f59e0b" stroke-width="1.5" opacity="0.5"/>' +
                        '<circle cx="30" cy="30" r="3" fill="#444"/>' +
                        '</svg>'
                    ),
                    labelHtml: cardBadgeLabelHtml(helpers, "Flow", SOLAR_CARD_METADATA.preview.badge),
                };
            }
            const isToday = getSolarMode(b) === "today";
            const netSample = isToday ? "18.4" : "+2.1";
            const unit = isToday ? "kWh" : "kW";
            const label = isToday ? "Today" : "Live";
            const positive = netSample.charAt(0) !== "-";
            const valueClass = positive ? "sp-solar-net-pos" : "sp-solar-net-neg";
            let iconHtml = cardSensorPreviewHtml(b, helpers, netSample, unit, "sp-solar-hero", valueClass);

            if (getSolarOption(b, "battery")) {
                iconHtml = '<span class="sp-solar-battery-corner">42%</span>' + iconHtml;
            }

            return {
                buttonClass: "sp-solar-card",
                iconHtml: iconHtml,
                labelHtml: cardBadgeLabelHtml(helpers, label, SOLAR_CARD_METADATA.preview.badge),
            };
        },
    });
}