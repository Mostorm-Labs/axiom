// Generated from W0 by tools/command-contract/generate.py.
export default {
  "LiveTarget": {
    "type": "object",
    "required": [
      "sessionId",
      "canvasId",
      "connectionId"
    ],
    "properties": {
      "sessionId": {
        "type": "string",
        "minLength": 1,
        "maxLength": 256
      },
      "canvasId": {
        "type": "string",
        "minLength": 1,
        "maxLength": 256
      },
      "connectionId": {
        "type": "string",
        "minLength": 1,
        "maxLength": 256
      }
    },
    "additionalProperties": false
  },
  "LiveBasis": {
    "type": "object",
    "required": [
      "owner",
      "documentId",
      "target",
      "generation"
    ],
    "properties": {
      "owner": {
        "type": "string"
      },
      "documentId": {
        "type": "string",
        "pattern": "^[0-9a-f]{32}$"
      },
      "target": {
        "type": "object",
        "required": [
          "runtimeEpoch",
          "viewId",
          "viewEpoch",
          "attachmentEpoch"
        ],
        "properties": {
          "runtimeEpoch": {
            "type": "string"
          },
          "viewId": {
            "type": "string"
          },
          "viewEpoch": {
            "type": "string"
          },
          "attachmentEpoch": {
            "type": "string"
          }
        }
      },
      "generation": {
        "type": "string"
      }
    },
    "description": "Complete opaque SDK basis from the selected live target; preserve every field and do not construct or narrow."
  },
  "Scene": {
    "type": "object",
    "description": "Scene JSON v1; validate with the matching SDK as well as its schema."
  },
  "Changes": {
    "type": "array",
    "maxItems": 4096,
    "items": {
      "type": "object"
    },
    "description": "Ordered Scene changes; complete before/after values as required by action."
  },
  "live_read": {
    "type": "object",
    "properties": {
      "target": {
        "$ref": "#/$defs/LiveTarget"
      }
    },
    "required": [
      "target"
    ]
  },
  "live_import": {
    "type": "object",
    "properties": {
      "target": {
        "$ref": "#/$defs/LiveTarget"
      },
      "basis": {
        "$ref": "#/$defs/LiveBasis"
      },
      "scene": {
        "$ref": "#/$defs/Scene"
      }
    },
    "required": [
      "target",
      "basis",
      "scene"
    ]
  },
  "live_patch": {
    "type": "object",
    "properties": {
      "target": {
        "$ref": "#/$defs/LiveTarget"
      },
      "basis": {
        "$ref": "#/$defs/LiveBasis"
      },
      "changes": {
        "$ref": "#/$defs/Changes"
      }
    },
    "required": [
      "target",
      "basis",
      "changes"
    ]
  },
  "live_patch_atomic": {
    "type": "object",
    "properties": {
      "target": {
        "$ref": "#/$defs/LiveTarget"
      },
      "basis": {
        "$ref": "#/$defs/LiveBasis"
      },
      "changes": {
        "$ref": "#/$defs/Changes"
      }
    },
    "required": [
      "target",
      "basis",
      "changes"
    ]
  },
  "live_screenshot": {
    "type": "object",
    "properties": {
      "target": {
        "$ref": "#/$defs/LiveTarget"
      }
    },
    "required": [
      "target"
    ]
  }
};
