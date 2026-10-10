# GCP Workload Identity Federation (X.509) — Setup Instructions

This guide walks you through setting up **Workload Identity Federation (WIF)** with **X.509 certificates** so the ESP32 gateway can authenticate to **Google Cloud Run** without storing a service account key on the device. The device uses its **ATECC608B-backed certificate** (or a PEM cert from config) for mTLS to the STS token endpoint, then exchanges the federated token for a Cloud Run ID token.

---

## 1. Prerequisites

- A GCP project with **Workload Identity Federation** and **IAM Credentials API** enabled.
- A **Cloud Run** service that accepts HTTPS POST and is configured to require IAM authentication (invoker role).
- A **device certificate** issued by a CA you control:
  - **Subject CN** (or another DN attribute) will be used as the federated identity (e.g. `device-01`).
  - **Key**: ECDSA P-256 (matches ATECC608B). The gateway needs the private key in config (`client_key_pem`) until opaque-key / sign-callback integration is available.
- The device certificate (and optional CA chain) for the trust anchor.

---

## 2. Create a Workload Identity Pool

1. In **Google Cloud Console** → **IAM & Admin** → **Workload Identity Federation**, click **Create pool** (or use gcloud below).

2. **gcloud** (replace `PROJECT_ID`, `POOL_ID`, and region as needed):

```bash
export PROJECT_ID=my-project
export PROJECT_NUMBER=$(gcloud projects describe $PROJECT_ID --format='value(projectNumber)')
export POOL_ID=gateway-pool
export REGION=global

gcloud iam workload-identity-pools create $POOL_ID \
  --project="$PROJECT_ID" \
  --location="$REGION" \
  --display-name="Gateway X.509 pool"
```

---

## 3. Create an X.509 Provider in the Pool

The provider trusts certificates signed by your **Root CA**. The **attribute mapping** defines how the certificate’s subject is mapped to a Google subject (e.g. `google.subject`).

1. Save your **Root CA** certificate (PEM) as `root-ca.pem`.

2. Create the provider (replace `PROVIDER_ID` and paths):

```bash
export PROVIDER_ID=gateway-x509

gcloud iam workload-identity-pools providers create-x509 $PROVIDER_ID \
  --project="$PROJECT_ID" \
  --location="$REGION" \
  --workload-identity-pool="$POOL_ID" \
  --display-name="Gateway device certs" \
  --attribute-mapping="google.subject=assertion.subject.dn.cn" \
  --trust-anchor-file=root-ca.pem
```

- **`google.subject=assertion.subject.dn.cn`** uses the certificate’s **CN** as the federated identity. You can use other mappings (e.g. SAN, O, OU) if your provider supports them; adjust accordingly.

3. **Audience** for the STS token exchange (used in gateway config as `audience`):

```text
//iam.googleapis.com/projects/PROJECT_NUMBER/locations/LOCATION/workloadIdentityPools/POOL_ID/providers/PROVIDER_ID
```

Example:

```text
//iam.googleapis.com/projects/123456789/locations/global/workloadIdentityPools/gateway-pool/providers/gateway-x509
```

Use your project **number** (not ID) and the same `location` and pool/provider IDs.

---

## 4. Service Account and IAM Binding

1. Create (or reuse) a **service account** that will be used to call **IAM Credentials** `generateIdToken` and that your Cloud Run service allows (e.g. `roles/run.invoker`).

2. Bind the **federated identity** (the certificate’s CN, e.g. `device-01`) to this service account:

```bash
export SA_EMAIL=gateway@${PROJECT_ID}.iam.gserviceaccount.com

# Principal format: principal://iam.googleapis.com/.../subject/CN_VALUE
gcloud iam service-accounts add-iam-policy-binding "$SA_EMAIL" \
  --project="$PROJECT_ID" \
  --role="roles/iam.workloadIdentityUser" \
  --member="principalSet://iam.googleapis.com/projects/$PROJECT_NUMBER/locations/$REGION/workloadIdentityPools/$POOL_ID/attribute.cn/device-01"
```

- Replace `device-01` with the **exact CN** (or mapped attribute value) of your device certificate. For a single device you can use `attribute.cn/DEVICE_CN`; for many devices consider `attribute.cn/*` or attribute conditions.

3. Ensure this service account can **invoke Cloud Run**:

```bash
export CLOUD_RUN_SERVICE=my-service  # your Cloud Run service name

gcloud run services add-iam-policy-binding $CLOUD_RUN_SERVICE \
  --project="$PROJECT_ID" \
  --region=us-central1 \
  --member="serviceAccount:$SA_EMAIL" \
  --role="roles/run.invoker"
```

---

## 5. Device Certificate and Private Key

- **Certificate**: Either  
  - **ATECC608B slot 8**: provision the device cert (signed by your CA) into slot 8; the gateway will read it via `tls_helper_get_device_cert_pem()`, or  
  - **Config**: set `client_cert_pem` in the egress config to the full PEM of the device cert.
- **Private key**: The TLS handshake to STS requires the client private key. Until the gateway supports an **opaque key** (sign callback from ATECC608B), you must provide the key in config as **`client_key_pem`** (PEM string). Prefer a key that is stored in secure storage (e.g. NVS or ATECC608B) and injected into config by your provisioning process rather than hardcoding in plain text.

The certificate’s **CN** (or whatever you mapped in the provider) must match the principal you used in the IAM binding (e.g. `device-01`).

---

## 6. Gateway Configuration

In your pipeline egress, set `type` to `gcp_wif` and fill the config (see [CONFIGURATION.md](../CONFIGURATION.md#gcp_wif--google-cloud-run-via-workload-identity-federation-x509)):

| Field | Value |
|-------|--------|
| `audience` | Full WIF audience (see step 3). |
| `service_account_email` | The SA that has WIF binding and Cloud Run invoker (e.g. `gateway@my-project.iam.gserviceaccount.com`). |
| `cloud_run_url` | Full Cloud Run URL (e.g. `https://my-service-xxxx.run.app/ingest`). This is also the ID token audience. |
| `client_key_pem` | PEM of the device’s private key (required for mTLS to STS). |
| `client_cert_pem` | Omit or leave empty to use ATECC608B slot 8; otherwise PEM of the device cert. |

Example (minimal; cert from ATECC608B):

```json
{
  "type": "gcp_wif",
  "config": {
    "audience": "//iam.googleapis.com/projects/123456789/locations/global/workloadIdentityPools/gateway-pool/providers/gateway-x509",
    "service_account_email": "gateway@my-project.iam.gserviceaccount.com",
    "cloud_run_url": "https://my-service-xxxx.run.app/ingest",
    "client_key_pem": "-----BEGIN EC PRIVATE KEY-----\n...\n-----END EC PRIVATE KEY-----\n",
    "client_cert_pem": ""
  }
}
```

---

## 7. Flow Summary

1. **STS**  
   Gateway POSTs to `https://sts.googleapis.com/v1/token` with **mTLS** (device cert + key) and form body:  
   `grant_type=urn:ietf:params:oauth:grant-type:token-exchange`,  
   `requested_token_type=urn:ietf:params:oauth:token-type:access_token`,  
   `subject_token_type=urn:ietf:params:google:token-type:certificate`,  
   `audience=<WIF audience>`,  
   and `subject_token=` (empty; identity from mTLS).  
   Response: **access_token** (federated token).

2. **IAM Credentials**  
   Gateway POSTs to  
   `https://iamcredentials.googleapis.com/v1/projects/-/serviceAccounts/<SA_EMAIL>:generateIdToken`  
   with `Authorization: Bearer <federated_token>` and body  
   `{"audience": "<cloud_run_url>", "includeEmail": true}`.  
   Response: **id_token** (JWT for Cloud Run).

3. **Cloud Run**  
   Gateway POSTs each message to `cloud_run_url` with  
   `Authorization: Bearer <id_token>`.

The gateway caches the ID token and refreshes it when expired or on 401.

---

## 8. STS subject_token for certificate-type WIF

For `subject_token_type=urn:ietf:params:google:token-type:certificate`, identity is derived exclusively from the client certificate in the mTLS handshake. See [Google STS Token Exchange](https://cloud.google.com/iam/docs/workload-identity-federation#token-exchange). The **subject_token** parameter must be empty; the gateway sends `subject_token=` in the form body.

---

## 9. References

- [Workload Identity Federation](https://cloud.google.com/iam/docs/workload-identity-federation)
- [Exchange token for Google Cloud credentials](https://cloud.google.com/iam/docs/workload-identity-federation#token-exchange)
- [IAM Credentials generateIdToken](https://cloud.google.com/iam/docs/reference/credentials/rest/v1/projects.serviceAccounts/generateIdToken)
- [Cloud Run IAM](https://cloud.google.com/run/docs/securing/authorization)
